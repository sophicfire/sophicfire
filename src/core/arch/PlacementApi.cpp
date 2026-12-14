// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50B: placing, moving and reading placed components, and bringing hosts and components up to date at the end of
// every undo step (core/arch/Placement.h). On a 35A wall the component is a 35A door or window (its `along` is s, its
// `sill` z), so the walls' own update keeps them; everything else is done here.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "core/ArchRecognize.h"  // card 50D: compass8
#include "core/Boolean.h"
#include "core/History.h"
#include "core/SketchModel.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ArchObjectModel.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/PlacementModel.h"

namespace dn::place {

using namespace detail;
namespace A = dn::arch;
namespace AD = dn::arch::detail;

const char* modeName(Mode m) { return m == Mode::Plan ? "plan" : m == Mode::Point ? "point" : "facade"; }
const char* panelName(Panel p) { return p == Panel::Follow ? "follow" : "flat"; }
const char* fromName(From f) { return f == From::Axis ? "axis" : "corner"; }

std::string Report::summary() const
{
    std::string s;
    for (const auto& n : notes) s += (s.empty() ? "" : " ") + n;
    return s;
}

namespace {

bool g_busy = false;
struct Busy {
    Busy() { g_busy = true; }
    ~Busy() { g_busy = false; }
};

Result refused(std::string why, std::string nearest = {})
{
    Result r;
    r.why = std::move(why);
    r.nearest = std::move(nearest);
    return r;
}

std::string keyOf(const Object& o) { return A::key(o.uuid); }

// "Window 12" (its name when it has one).
std::string labelOf(const Document& doc, const Object& o)
{
    if (!o.name.empty()) return o.name;
    std::string kind = "Component";
    if (auto i = o.geometry ? instanceOf(*o.geometry) : std::nullopt)
        if (component::TypePtr t = component::find(&doc, i->type)) kind = t->kind;
    if (auto d = A::dataOf(o)) kind = A::kindName(d->kind);
    if (const ON_Geometry* g = o.geometry.get(); kind == "Component" && g) kind = SketchModel::isSketch(*g) ? "Sketch solid" : "Polysurface";
    if (!kind.empty()) kind[0] = char(std::toupper(static_cast<unsigned char>(kind[0])));
    return kind + " " + std::to_string(o.id);
}

bool isWall(const Object& o) { return A::kindOf(o) == A::Kind::Wall; }
bool isArchOpening(const Object& o) { return A::kindOf(o) == A::Kind::Door || A::kindOf(o) == A::Kind::Window; }

// What a host's form is (its own geometry when it has no openings yet).
std::shared_ptr<const ON_Geometry> formNow(const Object& h)
{
    if (auto f = h.geometry ? hostFormOf(*h.geometry) : std::nullopt) return f->form;
    return h.geometry;
}

std::string sigOf(const Document& doc, const component::Type& t, const Kit& kit, const Landing& l, const Placement& at)
{
    char b[64];
    std::string s = json::write(t.json);
    auto n = [&](double v) {
        std::snprintf(b, sizeof b, "%.9g;", std::abs(v) < 1e-12 ? 0.0 : v);
        s += b;
    };
    n(kit.frameWidth), n(kit.frameDepth), n(kit.pane), n(kit.mullion), n(kit.paneWidth), n(kit.reveal), n(kit.door), n(kit.holeOnly);
    n(l.w), n(l.h), n(l.u0), n(l.u1), n(l.thickness);
    for (const ON_3dPoint& p : {l.frame.origin, ON_3dPoint(l.frame.xaxis), ON_3dPoint(l.frame.yaxis)}) n(p.x), n(p.y), n(p.z);
    for (const auto& p : l.strip) n(p.x), n(p.y), n(p.z);
    s += panelName(at.panel);
    n(at.depth);
    n(double(doc.units()));
    return s;
}

std::string prismSig(const Landing& l, const Fit& f, const Placement& at)
{
    char b[64];
    std::string s;
    for (const ON_3dPoint& p : {l.frame.origin, ON_3dPoint(l.frame.xaxis), ON_3dPoint(l.frame.yaxis)})
        for (double v : {p.x, p.y, p.z}) std::snprintf(b, sizeof b, "%.9g;", v), s += b;
    for (double v : {l.u0, l.u1, l.h, l.thickness, f.bendOut, f.bendIn, at.depth}) std::snprintf(b, sizeof b, "%.9g;", v), s += b;
    return s + "|";
}

// The other openings of a host (their last landed outlines), all but `skip`.
std::vector<Other> othersOn(const Document& doc, const std::string& hostKey, ObjectId skip)
{
    std::vector<Other> out;
    for (const Object& o : doc.objects()) {
        if (o.id == skip || !o.geometry) continue;
        auto i = instanceOf(*o.geometry);
        if (!i || i->host != hostKey || !i->landed || i->state != "cut") continue;
        out.push_back({i->outline(), i->frame.zaxis, labelOf(doc, o)});
    }
    return out;
}

// The form cut by the prisms: one object (its pieces kept together); a Sketch host stays a Sketch object.
std::unique_ptr<ON_Geometry> cutForm(const Document& doc, const ON_Geometry& form, const std::vector<std::unique_ptr<ON_Brep>>& prisms, std::string& why)
{
    if (prisms.empty()) return std::unique_ptr<ON_Geometry>(form.Duplicate());
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = ON_Brep::Cast(&form);
    if (!b)
        if (const ON_Extrusion* e = ON_Extrusion::Cast(&form)) holder.reset(e->BrepForm()), b = holder.get();
    if (!b) {
        why = "it is no polysurface";
        return nullptr;
    }
    std::unique_ptr<ON_Brep> solid(b->Duplicate());
    if (solid->SolidOrientation() < 0) solid->Flip();
    std::vector<const ON_Brep*> second;
    for (const auto& p : prisms) second.push_back(p.get());
    BooleanResult r = booleanSets({solid.get()}, second, BooleanOp::Difference, std::max(doc.absoluteTolerance(), 1e-6));
    if (!r.error.empty() || r.breps.empty()) {
        why = r.error.empty() ? std::string("nothing was left") : r.error;
        return nullptr;
    }
    std::unique_ptr<ON_Brep> out = std::move(r.breps[0]);
    for (size_t i = 1; i < r.breps.size(); ++i) out->Append(*r.breps[i]);
    if (SketchModel::isSketch(form)) {
        SketchModel sm(std::max(doc.absoluteTolerance(), 1e-6), ON_PI / 180);
        std::string w;
        if (sm.fromGeometry(*out, false, &w)) {
            auto gs = sm.toGeometry();
            if (!gs.empty() && gs[0]) return std::move(gs[0]);
        }
    }
    return out;
}

// The placement a moved component says (read from where its frame is now).
Placement fromFrame(const Document& doc, HostView& v, const Instance& I, double w, double h)
{
    Placement p = I.at;
    p.span = -1;
    const ON_Plane& F = I.frame;
    const ON_3dPoint centre = F.origin + ((I.u0 + I.u1) / 2) * F.xaxis + (h / 2) * F.yaxis;
    switch (p.mode) {
    case Mode::Facade: {
        const double z0 = baseHeight(doc, v, p);
        p.z = centre.z - h / 2 - z0;
        const auto& ps = v.sectionAt(centre.z);
        double best = 1e300;
        for (size_t i = 0; i < ps.size(); ++i) {
            double d = 0;
            ps[i].nearest(centre, &d);
            if (d < best) best = d, p.piece = int(i);
        }
        if (ps.empty()) break;
        const Piece& pc = ps[size_t(p.piece)];
        const double along = pc.nearest(centre);
        Placement zero = p;
        zero.s = 0, zero.span = -1;
        const Landing l0 = land(doc, v, zero, w, h);
        if (!l0.ok) break;
        double s = along - l0.from;
        if (pc.closed) {
            s = pc.wrap(s);
            if (p.from == From::Axis && s > pc.len / 2) s -= pc.len;
        }
        p.s = s;
        p.anchor = l0.anchor, p.anchorDir = l0.anchorDir;
        break;
    }
    case Mode::Plan: p.x = centre.x, p.y = centre.y; break;
    case Mode::Point: p.point = centre, p.normal = F.zaxis; break;
    }
    return p;
}

// ---------------------------------------------------------------- 35A walls

struct WallPlace {
    double along = 0, sill = 0, w = 0, h = 0;
    bool door = false;
};

std::string wallFit(const AD::Model& m, const AD::WallR& W, const WallPlace& p, size_t skipItem, double gap, double tol)
{
    if (p.along - p.w / 2 < -tol) return "it goes past the wall's start";
    if (p.along + p.w / 2 > W.len + tol) return "it goes past the wall's end";
    if (p.sill < -tol) return "it goes below the wall's base";
    if (p.sill + p.h > W.z1 - W.z0 + tol) return "it is higher than the wall";
    auto cornerAt = [](const std::string& join) { return join.rfind("end", 0) != 0 && join.rfind("butt", 0) != 0; };
    if (cornerAt(W.joinA) && p.along - p.w / 2 < gap - tol)
        return "it is " + number(std::max(0.0, p.along - p.w / 2)) + " from the wall's corner at its start (" + number(gap) + " at least: CornerGap=)";
    if (cornerAt(W.joinB) && W.len - (p.along + p.w / 2) < gap - tol)
        return "it is " + number(std::max(0.0, W.len - p.along - p.w / 2)) + " from the wall's corner at its end (" + number(gap) + " at least: CornerGap=)";
    for (const AD::OpeningR& o : m.openings) {
        if (o.item == skipItem || o.wall < 0 || &m.walls[size_t(o.wall)] != &W) continue;
        const bool across = std::min(p.along + p.w / 2, o.along + o.w / 2) - std::max(p.along - p.w / 2, o.along - o.w / 2) > tol;
        const bool up = std::min(p.sill + p.h, o.sill + o.h) - std::max(p.sill, o.sill) > tol;
        if (across && up) return "it overlaps " + AD::label(m, o.item);
    }
    return {};
}

std::string wallNearest(const AD::Model& m, const AD::WallR& W, const WallPlace& p, size_t skip, double gap, double tol, double step,
                        double sBase, std::string* widthHint)
{
    std::string best;
    double bestD = 1e300;
    for (int k = 1; k <= 400; ++k)
        for (int sgn : {1, -1}) {
            const double d = k * step;
            if (d >= bestD) continue;
            WallPlace q = p;
            q.along += sgn * d;
            if (wallFit(m, W, q, skip, gap, tol).empty()) bestD = d, best = "S=" + number(q.along - sBase) + " Z=" + number(q.sill);
            if (!p.door) {
                q = p;
                q.sill += sgn * d;
                if (q.sill >= -tol && wallFit(m, W, q, skip, gap, tol).empty() && d < bestD) bestD = d, best = "S=" + number(p.along - sBase) + " Z=" + number(q.sill);
            }
        }
    if (widthHint) {
        widthHint->clear();
        for (WallPlace q = p; q.w - step >= step * 3;) {
            q.w -= step;
            if (wallFit(m, W, q, skip, gap, tol).empty()) {
                *widthHint = "Width=" + number(q.w);
                break;
            }
        }
    }
    return best;
}

// Where a grid axis crosses a wall's line: the length along it (nothing when it does not).
std::optional<double> axisAlong(const Document& doc, const std::string& axisKey, const AD::WallR& W)
{
    const Object* g = A::byKey(doc, axisKey);
    auto d = g ? A::dataOf(*g) : std::nullopt;
    ON_3dPoint a, b;
    if (d && d->kind == A::Kind::Grid && d->pts.size() >= 2) a = d->pts[0], b = d->pts[1];
    else if (const ON_Curve* c = g ? ON_Curve::Cast(g->geometry.get()) : nullptr; c && c->IsLinear()) a = c->PointAtStart(), b = c->PointAtEnd();
    else return std::nullopt;
    const ON_2dVector u(b.x - a.x, b.y - a.y);
    const double den = W.d.x * u.y - W.d.y * u.x;  // d x u
    if (std::abs(den) < 1e-12) return std::nullopt;
    const ON_2dVector w(a.x - W.a.x, a.y - W.a.y);
    const double s = (w.x * u.y - w.y * u.x) / den;  // along the wall from its start: (a - start) x u / (d x u)
    if (s < -1e-9 || s > W.len + 1e-9) return std::nullopt;
    return s;
}

double levelElevation(const Document& doc, const std::string& key, double fallback)
{
    if (const Object* o = A::byKey(doc, key))
        if (auto d = A::dataOf(*o); d && d->kind == A::Kind::Level) return d->params.num("elevation", fallback);
    return fallback;
}

Result placeOnWall(Document& doc, const Request& r, const Object& wall)
{
    if (r.at.mode != Mode::Facade) return refused("a 35A wall takes Mode=Facade (S along it, Z above its base)");
    AD::Model m = AD::readModel(doc, false);
    AD::resolve(m);
    const auto it = m.byKey.find(keyOf(wall));
    if (it == m.byKey.end() || !m.wallOfItem.count(it->second)) return refused("the wall has no length");
    const AD::WallR& W = m.walls[size_t(m.wallOfItem[it->second])];
    std::string why;
    const std::string typeId = r.type.empty() ? "arch-window" : r.type;
    component::TypePtr t = component::find(&doc, typeId, &why);
    if (!t) return refused(why);
    if (t->builder != "arch.opening" || (t->kind != "door" && t->kind != "window"))
        return refused("on a 35A wall the component is a 35A door or window: give a type made by arch.opening (arch-window, arch-door or a copy of one); " +
                       t->id + " is made by " + t->builder);
    WallPlace p;
    p.door = t->kind == "door";
    p.w = r.sizes.num("width", AD::typeDefault(doc, t.get(), "width", p.door ? 900 : 1200));
    p.h = r.sizes.num("height", AD::typeDefault(doc, t.get(), "height", p.door ? 2100 : 1500));
    double z = r.haveZ ? r.at.z : (p.door ? 0 : AD::typeDefault(doc, t.get(), "sill", 900));
    if (!r.at.level.empty()) z += levelElevation(doc, r.at.level, W.z0) - W.z0;
    p.sill = p.door ? 0 : z;
    if (p.door && std::abs(z) > m.tol * 10) return refused("a 35A door stands on its wall's base (Z=0)");
    double sBase = 0;
    if (r.at.from == From::Axis) {
        auto x = axisAlong(doc, r.at.axis, W);
        if (!x) return refused("the axis does not cross the wall");
        sBase = *x;
    }
    if (r.haveS) p.along = sBase + r.at.s;
    else if (r.near) p.along = (ON_2dPoint(r.near->x, r.near->y) - W.a) * W.d;
    else return refused("say where along the wall: S= (from its start), or At=x,y,z");
    const double gap = r.at.cornerGap >= 0 ? r.at.cornerGap : A::mm(doc, 300);
    if (std::string w = wallFit(m, W, p, size_t(-1), gap, m.tol * 10); !w.empty()) {
        std::string hint;
        std::string near = wallNearest(m, W, p, size_t(-1), gap, m.tol * 10, A::mm(doc, 100), sBase, &hint);
        if (near.empty()) near = hint;
        return refused(w, near);
    }
    json::Value params = json::Value::object();
    params.set("type", json::Value::string(t->id));
    params.set("width", json::Value::number(p.w));
    params.set("height", json::Value::number(p.h));
    if (!p.door) params.set("sill", json::Value::number(p.sill));
    params.set("along", json::Value::number(p.along));
    if (r.at.from == From::Axis) {
        params.set("axis", json::Value::string(r.at.axis));
        params.set("s", json::Value::number(p.along - sBase));
    }
    const std::string wallName = labelOf(doc, wall);  // (the wall is not kept past adding)
    const ObjectId id = A::addOpening(doc, p.door ? A::Kind::Door : A::Kind::Window, wall.id, params, std::nullopt, &why);
    if (!id) return refused(why);
    Result res;
    res.ok = true;
    res.id = id;
    res.said = (p.door ? std::string("Door ") : std::string("Window ")) + t->id + " placed in " + wallName + ": S=" + number(p.along - sBase) +
               " from its " + (r.at.from == From::Axis ? "axis" : "start") + ", Z=" + number(p.sill) + ", " + number(p.w) + " x " + number(p.h) + ".";
    return res;
}

Result moveOnWall(Document& doc, const Object& o, const json::Value& patch)
{
    AD::Model m = AD::readModel(doc, false);
    AD::resolve(m);
    const auto it = m.byKey.find(keyOf(o));
    if (it == m.byKey.end()) return refused("it is not in the model");
    const AD::OpeningR* op = nullptr;
    for (const AD::OpeningR& x : m.openings)
        if (x.item == it->second) op = &x;
    if (!op || op->wall < 0) return refused("it is not in a wall");
    const AD::WallR& W = m.walls[size_t(op->wall)];
    const A::Data& d = m.items[it->second].d;
    for (const auto& [k, v] : patch.fields)
        if (k != "s" && k != "z" && k != "ds" && k != "dz" && k != "width" && k != "height" && k != "corner_gap" && k != "level" && k != "from" && k != "axis")
            return refused("a 35A door or window moves by S=, Z=, DS=, DZ=, Level=, From=, Axis= (and Width=, Height=); " + k + " is no part of it");
    std::string axis = AD::str(d, "axis");
    if (patch.get("from")) axis = patch.str("from") == "axis" ? patch.str("axis", axis) : std::string();
    else if (patch.get("axis")) axis = patch.str("axis");
    double sBase = 0;
    if (!axis.empty()) {
        auto x = axisAlong(doc, axis, W);
        if (!x) return refused("the axis does not cross the wall");
        sBase = *x;
    }
    WallPlace p;
    p.door = op->door, p.w = patch.num("width", op->w), p.h = patch.num("height", op->h);
    p.along = op->along, p.sill = op->sill;
    if (patch.get("s")) p.along = sBase + patch.num("s");
    p.along += patch.num("ds", 0);
    if (patch.get("z")) {
        p.sill = patch.num("z");
        if (const std::string lv = patch.str("level"); !lv.empty()) p.sill += levelElevation(doc, lv, W.z0) - W.z0;
    }
    p.sill += patch.num("dz", 0);
    if (p.door && std::abs(p.sill) > m.tol * 10) return refused("a 35A door stands on its wall's base (Z=0)");
    const double gap = patch.num("corner_gap", A::mm(doc, 300));
    if (std::string w = wallFit(m, W, p, it->second, gap, m.tol * 10); !w.empty()) {
        std::string hint;
        std::string near = wallNearest(m, W, p, it->second, gap, m.tol * 10, A::mm(doc, 100), sBase, &hint);
        if (near.empty()) near = hint;
        return refused(w, near);
    }
    json::Value q = json::Value::object();
    q.set("along", json::Value::number(p.along));
    if (!p.door) q.set("sill", json::Value::number(p.sill));
    q.set("width", json::Value::number(p.w));
    q.set("height", json::Value::number(p.h));
    std::string why;
    // The axis is kept as data the 35A update reads (s from the axis); dropped when measured from the start again.
    std::optional<A::Data> nd = A::dataOf(o);
    if (!nd) return refused("it has no parameters");
    json::Value params = nd->params;
    for (const auto& [k, v] : q.fields) params.set(k, v);
    json::Value kept = json::Value::object();
    for (const auto& [k, v] : params.fields)
        if (k != "axis" && k != "s") kept.set(k, v);
    if (!axis.empty()) kept.set("axis", json::Value::string(axis)), kept.set("s", json::Value::number(p.along - sBase));
    nd->params = kept;
    nd->moved = false;
    std::unique_ptr<ON_Geometry> g(o.geometry->Duplicate());
    A::setData(*g, *nd);
    const ObjectId id = o.id;  // (the object is not kept past the change)
    const std::string name = labelOf(doc, o);
    if (!doc.replace(id, *g)) return refused("it could not be changed");
    const A::Report rep = A::update(doc);
    Result res;
    res.ok = true;
    res.id = id;
    res.said = name + " moved: S=" + number(p.along - sBase) + " Z=" + number(p.sill) + ", " + number(p.w) + " x " + number(p.h) + ".";
    if (const std::string s = rep.summary(); !s.empty()) res.said += " " + s;
    return res;
}

Info wallDetails(const Document& doc, const Object& o)
{
    AD::Model m = AD::readModel(doc, false);
    AD::resolve(m);
    const auto it = m.byKey.find(keyOf(o));
    if (it == m.byKey.end()) return Info();
    for (const AD::OpeningR& op : m.openings) {
        if (op.item != it->second) continue;
        Info r = Info::mapOf();
        r.set("type", Info::of(op.type));
        const A::Data& d = m.items[op.item].d;
        const std::string axis = AD::str(d, "axis");
        r.set("mode", Info::of("facade"));
        r.set("s", Info::of(axis.empty() ? op.along : AD::num(d, "s", 0)));
        r.set("z", Info::of(op.sill));
        r.set("piece", Info::of(0));
        r.set("from", Info::of(axis.empty() ? "corner" : "axis"));
        r.set("along", Info::of(op.along));
        if (op.wall >= 0) {
            const AD::WallR& W = m.walls[size_t(op.wall)];
            Info h = Info::mapOf();
            h.set("id", Info::of(double(m.items[W.item].id)));
            h.set("kind", Info::of("wall"));
            r.set("host", h);
            if (const AD::LevelR* L = AD::levelByKey(m, W.level)) r.set("level", Info::of(L->name));
            r.set("measured_from", Info::of(axis.empty() ? "the wall's start" : "its axis"));
        }
        if (!axis.empty())
            if (const Object* g = A::byKey(doc, axis)) r.set("axis", Info::of(g->name.empty() ? std::to_string(g->id) : g->name));
        r.set("width", Info::of(op.w));
        r.set("height", Info::of(op.h));
        r.set("panel", Info::of("flat"));
        r.set("state", Info::of(op.fits ? "cut" : "not cut"));
        if (!op.fits) r.set("why", Info::of(op.why));
        return r;
    }
    return Info();
}

// The quick test whether anything of a host or its components changed since it was last brought up to date (the
// geometries are kept weakly: one gone is a change).
using State = std::vector<std::weak_ptr<const ON_Geometry>>;
struct Seen {
    State state;
    std::string types;  // the types its components use, as written (an edited type makes them again)
};
std::map<std::pair<const Document*, ObjectId>, Seen>& seen()
{
    static std::map<std::pair<const Document*, ObjectId>, Seen> m;
    return m;
}

std::string typesOf(const Document& doc, const std::vector<ObjectId>& comps)
{
    std::string s;
    for (ObjectId c : comps)
        if (const Object* o = doc.find(c); o && o->geometry)
            if (auto i = instanceOf(*o->geometry)) {
                component::TypePtr t = component::find(&doc, i->type);
                s += t ? json::write(t->json) : std::string("-");
                s += "|";
            }
    return s;
}

State stateOf(const Document& doc, ObjectId host, const std::vector<ObjectId>& comps)
{
    State s;
    if (const Object* h = doc.find(host)) s.push_back(h->geometry);
    for (ObjectId c : comps)
        if (const Object* o = doc.find(c)) s.push_back(o->geometry);
    return s;
}

bool sameState(const State& a, const State& b)
{
    if (a.size() != b.size() || a.empty()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        auto x = a[i].lock(), y = b[i].lock();
        if (!x || !y || x.get() != y.get()) return false;
    }
    return true;
}

// Card 50C: a Sketch window's signature (its type, its own values, where it landed) and its share of the host's cut.
std::string sketchSig(const Document& doc, const component::Type& t, const Instance& I, const Landing& l)
{
    char b[64];
    std::string s = "sketch|" + json::write(t.json) + json::write(I.sizes);
    for (const ON_3dPoint& p : {l.frame.origin, ON_3dPoint(l.frame.xaxis), ON_3dPoint(l.frame.yaxis)})
        for (double v : {p.x, p.y, p.z}) std::snprintf(b, sizeof b, "%.9g;", std::abs(v) < 1e-12 ? 0.0 : v), s += b;
    for (double v : {l.w, l.h, double(doc.units())}) std::snprintf(b, sizeof b, "%.9g;", v), s += b;
    return s;
}

// Card 50C: a Sketch window or door waiting for the Sketch tool to cut it (after the other components are landed).
struct SketchJob {
    ObjectId id = 0;
    std::string name;
    component::TypePtr type;
    Instance I, before;
    Landing L;
    bool make = false;  // its geometry made again
};

// Card 50C: a Sketch host a Sketch tool edited (its record of its uncut form is gone, its Sketch windows' openings are
// still in it): each opening found where the edit took it and filled, so the host has its form again. `moved`: the
// windows found, with where they are now.
std::shared_ptr<ON_Geometry> followSketchEdit(const Document& doc, const ON_Geometry& g, const std::vector<ObjectId>& comps,
                                              std::map<ObjectId, ON_Plane>& moved, std::vector<std::string>& notes, const std::string& hostName)
{
    SketchModel m(std::max(doc.absoluteTolerance(), 1e-6), ON_PI / 180);
    if (!m.fromGeometry(g)) return nullptr;
    int found = 0, lost = 0;
    for (ObjectId cid : comps) {
        const Object* C = doc.find(cid);
        auto I = C && C->geometry ? instanceOf(*C->geometry) : std::nullopt;
        if (!I || !I->inHost || !I->landed || I->state != "cut") continue;
        component::TypePtr t = component::find(&doc, I->type);
        ON_Plane now;
        double thick = 0;
        const double reach = std::max(A::mm(doc, 3000), 2 * std::max(I->w, I->h));
        if (!findSketchOpening(m, I->frame, I->w, I->h, reach, now, thick) || !fillSketchOpening(m, now, I->w, I->h, thick, t && t->kind == "door")) {
            ++lost;
            continue;
        }
        moved[cid] = now;
        ++found;
    }
    if (!found) return nullptr;
    if (lost) notes.push_back(tr("%1 was edited: %2 of its openings could not be found in it and stay as they are.", hostName, std::to_string(lost)));
    auto gs = m.toGeometry();
    if (gs.empty() || !gs[0]) return nullptr;
    return std::shared_ptr<ON_Geometry>(gs[0].release());
}

// Card 50D: a host edited by another command with its openings cut in it (push_face on its roof or its back; the
// edit may also drop its record of its uncut form): its openings filled again, so its new form has none (else its
// sections walk round the reveals, and every component after the first is "round a corner" and lost). Each flat
// opening still where it was cut (a ray from outside at its middle passes the face plane) gets a prism from its face
// plane as deep as the edited host is open there (a recess: to its bottom; through: the thickness beside it) joined
// back. Null when nothing was filled (or the union failed: the edited geometry is used as it is, as before).
std::shared_ptr<ON_Geometry> filledForm(const Document& doc, const ON_Geometry& edited, const std::vector<ObjectId>& comps)
{
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = ON_Brep::Cast(&edited);
    if (!b)
        if (const ON_Extrusion* e = ON_Extrusion::Cast(&edited)) holder.reset(e->BrepForm()), b = holder.get();
    if (!b || SketchModel::isSketch(edited)) return nullptr;
    HostView now(doc, edited);
    if (!now.ok()) return nullptr;
    const double R = now.mm(500), eps = now.mm(5);
    std::vector<std::unique_ptr<ON_Brep>> fills;
    for (ObjectId cid : comps) {
        const Object* C = doc.find(cid);
        auto I = C && C->geometry ? instanceOf(*C->geometry) : std::nullopt;
        if (!I || !I->landed || I->state != "cut" || I->inHost || I->pending || I->at.panel != Panel::Flat) continue;
        const ON_Plane& F = I->frame;
        const ON_3dVector z = F.zaxis;
        const ON_3dPoint mid = F.origin + (I->h / 2) * F.yaxis + ((I->u0 + I->u1) / 2) * F.xaxis;
        ON_3dVector n;
        double t = 0, depth = 0;
        if (now.ray(mid + R * z, -z, t, n)) {
            // Card 50E: the ray left the form there (its first face looks the way it goes): the host now stands out in
            // front of where the opening was (a curved facade bulging further, made again by its history), so the
            // edited form has no opening there to fill. (A prism from the old face plane reached through the host and
            // stood out of its back wall.)
            if (n * (-z) > 0) continue;
            if (t < R + eps) continue;  // filled or moved: leave it
            depth = t - R;              // a recess: to its bottom
            // An opening only where the host beside it still stands near the old face plane. When the whole face went back
            // there is none: the prism to the new face made a bracket sticking out of it, and the component landed on that.
            bool beside = false;
            const double um = (I->u0 + I->u1) / 2, vm = I->h / 2, out = now.mm(200);
            for (const ON_2dPoint& q : {ON_2dPoint(I->u0 - out, vm), ON_2dPoint(I->u1 + out, vm), ON_2dPoint(um, I->h + out), ON_2dPoint(um, -out)}) {
                double ts = 0;
                ON_3dVector ns;
                beside = beside || (now.ray(F.origin + q.x * F.xaxis + q.y * F.yaxis + R * z, -z, ts, ns) && ts < R + 0.5 * depth);
            }
            if (!beside) continue;
        } else {
            // Through: the thickness beside it.
            const ON_3dPoint side = F.origin + (I->h / 2) * F.yaxis + (I->u1 + now.mm(200)) * F.xaxis;
            double t1 = 0, t2 = 0;
            if (!now.ray(side + R * z, -z, t1, n) || !now.ray(side + (R - t1 - now.mm(1)) * z, -z, t2, n)) continue;
            depth = t2 + now.mm(1);
        }
        if (!(depth > now.tol())) continue;
        SketchModel sm(now.tol(), ON_PI / 180);
        auto P = [&](double u, double v) { return F.origin + u * F.xaxis + v * F.yaxis; };
        if (!s1001::addPrism(sm, {P(I->u0, 0), P(I->u1, 0), P(I->u1, I->h), P(I->u0, I->h)}, -depth * z)) continue;
        if (auto p = sm.toBrep()) fills.push_back(std::move(p));
    }
    if (fills.empty()) return nullptr;
    std::unique_ptr<ON_Brep> solid(b->Duplicate());
    if (solid->SolidOrientation() < 0) solid->Flip();
    std::vector<const ON_Brep*> second;
    for (const auto& p : fills) second.push_back(p.get());
    BooleanResult r = booleanSets({solid.get()}, second, BooleanOp::Union, std::max(doc.absoluteTolerance(), 1e-6));
    if (!r.error.empty() || r.breps.size() != 1 || !r.breps[0]->IsSolid()) return nullptr;
    return std::shared_ptr<ON_Geometry>(r.breps[0].release());
}

// Card 58A (batch46 L14): a component that no longer fits its host ("not cut") or lost it ("lost") was drawn as it was,
// in the air, nothing showing its state. Now it is drawn pale grey and dashed, its user text "Placement.State" giving why;
// when it fits again its own colour and linetype come back (kept in "Placement.Before").
constexpr const char* kStateKey = "Placement.State";
constexpr const char* kBeforeKey = "Placement.Before";

void showState(Document& doc, ObjectId id, const std::string& state, const std::string& why)
{
    const Object* o = doc.find(id);
    if (!o) return;
    const auto had = o->userStrings;
    auto strings = had;
    auto at = [&](const char* key) {
        return std::find_if(strings.begin(), strings.end(), [&](const auto& kv) { return kv.first == key; });
    };
    const bool off = state == "not cut" || state == "lost";
    const bool marked = at(kBeforeKey) != strings.end();
    if (off) {
        const std::string said = (state == "lost" ? "lost: " : "does not fit: ") + why;
        if (!marked) {
            const ON_Color c = o->color;
            char b[64];
            if (c == ON_Color::UnsetColor) std::snprintf(b, sizeof b, "colour=layer;linetype=%d", o->linetype);
            else std::snprintf(b, sizeof b, "colour=%d,%d,%d;linetype=%d", c.Red(), c.Green(), c.Blue(), o->linetype);
            strings.push_back({kBeforeKey, b});
            doc.setObjectColor(id, ON_Color(200, 202, 205));
            const int dashed = doc.linetypeIndex(L"Dashed");
            if (dashed >= 0) doc.setObjectLinetype(id, dashed);
        }
        if (auto s = at(kStateKey); s != strings.end()) s->second = said;
        else strings.push_back({kStateKey, said});
        if (strings != had) doc.setObjectUserStrings(id, strings);
        return;
    }
    if (!marked) return;
    const std::string before = at(kBeforeKey)->second;
    int r = -1, g = -1, bl = -1, lt = -1;
    if (std::sscanf(before.c_str(), "colour=%d,%d,%d;linetype=%d", &r, &g, &bl, &lt) == 4) doc.setObjectColor(id, ON_Color(r, g, bl));
    else {
        doc.setObjectColor(id, ON_Color::UnsetColor);
        std::sscanf(before.c_str(), "colour=layer;linetype=%d", &lt);
    }
    doc.setObjectLinetype(id, lt);
    strings.erase(std::remove_if(strings.begin(), strings.end(), [](const auto& kv) { return kv.first == kStateKey || kv.first == kBeforeKey; }), strings.end());
    doc.setObjectUserStrings(id, strings);
}

void updateHost(Document& doc, ObjectId hid, std::vector<ObjectId> comps, Report& rep)
{
    const Object* H = doc.find(hid);
    if (!H || !H->geometry) return;
    std::sort(comps.begin(), comps.end());
    auto& cache = seen()[{&doc, hid}];
    if (sameState(cache.state, stateOf(doc, hid, comps)) && cache.types == typesOf(doc, comps)) return;
    const std::string hostKey = keyOf(*H), hostName = labelOf(doc, *H);
    const auto hf = hostFormOf(*H->geometry);
    std::shared_ptr<const ON_Geometry> form;
    bool formChanged = false, hostMoved = false;
    ON_Xform hostXf = ON_Xform::IdentityTransformation;
    std::map<ObjectId, ON_Plane> sketchMoved;  // card 50C: Sketch windows a Sketch edit of their host carried
    const double printTol = std::max(doc.absoluteTolerance() * 10, A::mm(doc, 0.01));
    if (hf && samePrint(printOf(*H->geometry), hf->print, printTol)) {
        form = hf->form;
        hostMoved = hf->moved, hostXf = hf->xf;
    } else {
        std::shared_ptr<ON_Geometry> g(H->geometry->Duplicate());
        dropHostForm(*g);
        bool followed = false;
        if (SketchModel::isSketch(*g))
            if (auto f = followSketchEdit(doc, *g, comps, sketchMoved, rep.notes, hostName)) {
                g = f;
                followed = true;
                rep.notes.push_back(tr("%1 was edited: its Sketch windows and doors went with it (%2).", hostName, std::to_string(sketchMoved.size())));
            }
        if (!followed)
            if (auto filled = filledForm(doc, *g, comps)) g = filled;  // card 50D
        form = g;
        formChanged = true;
        if (hf && !followed) rep.notes.push_back(tr("%1 was changed with its openings cut in it: they are cut again into it as it is now.", hostName));
    }
    if (comps.empty()) {
        if (hf) {
            std::unique_ptr<ON_Geometry> g(form->Duplicate());
            g->CopyUserData(*H->geometry, ON_nil_uuid, ON_Object::UserDataConflictResolution::destination_object);
            dropHostForm(*g);
            historyKeep(hid);
            if (doc.replace(hid, *g)) rep.recut.push_back(hid);
        }
        seen().erase({&doc, hid});
        return;
    }
    HostView view(doc, *form);
    const bool sketchHost = SketchModel::isSketch(*form);
    std::vector<Other> accepted;
    std::vector<std::unique_ptr<ON_Brep>> prisms;
    std::vector<SketchJob> jobs;
    std::string cutSig;
    for (ObjectId cid : comps) {
        const Object* C = doc.find(cid);
        if (!C || !C->geometry) continue;
        const std::string name = labelOf(doc, *C);
        Instance I = *instanceOf(*C->geometry);
        const Instance before = I;
        if (auto it = sketchMoved.find(cid); it != sketchMoved.end()) I.frame = it->second, I.moved = true;  // read again where it went
        const bool pending = before.pending;  // card 50C: baked, not yet taken as placed: read where it stands
        if (pending) I.moved = true;
        std::string why;
        component::TypePtr t = component::find(&doc, I.type, &why);
        Kit kit;
        if (t && !kitOf(doc, *t, I.sizes, kit, why)) t.reset();
        const bool sketchMade = t && sketchHost && viaSketch(*t);
        double w = 0, h = 0;
        if (t) sizesOf(doc, *t, I.sizes, w, h);
        if (hostMoved) {
            if (I.at.anchor.IsValid()) {
                ON_3dPoint tip = I.at.anchor + I.at.anchorDir;
                I.at.anchor.Transform(hostXf), tip.Transform(hostXf);
                I.at.anchorDir = tip - I.at.anchor;
                I.at.anchorDir.z = 0;
                I.at.anchorDir.Unitize();
            }
            if (!I.moved) {
                if (I.at.mode == Mode::Plan) {
                    ON_3dPoint c(I.at.x, I.at.y, I.frame.origin.z);
                    c.Transform(hostXf);
                    I.at.x = c.x, I.at.y = c.y;
                } else if (I.at.mode == Mode::Point && I.at.point.IsValid()) {
                    ON_3dPoint tip = I.at.point + I.at.normal;
                    I.at.point.Transform(hostXf), tip.Transform(hostXf);
                    I.at.normal = tip - I.at.point;
                    I.at.normal.Unitize();
                }
            }
        }
        Landing L;
        Fit fit;
        if (!t) {
            L.lost = "its type " + I.type + " is gone" + (why.empty() ? std::string() : " (" + why + ")");
        } else if (!view.ok()) {
            L.lost = "the host " + view.why();
        } else {
            Placement wanted = I.moved ? fromFrame(doc, view, I, w, h) : I.at;
            L = land(doc, view, wanted, w, h);
            L.styleDepth = kit.style ? kit.styleD : 0;
            fit = L.ok ? check(view, L, wanted, accepted) : Fit{false, L.lost};
            if (I.moved && !fit.ok && !pending) {
                std::string hint;
                const std::string near = L.ok ? nearestFit(doc, view, wanted, w, h, accepted, &hint) : std::string();
                rep.notes.push_back(tr("%1 cannot go where it was moved: %2; it is put back.", name, fit.why) +
                                    (near.empty() ? std::string() : " " + tr("Nearest that fits: %1.", near)));
                wanted = I.at;
                L = land(doc, view, wanted, w, h);
                L.styleDepth = kit.style ? kit.styleD : 0;
                fit = L.ok ? check(view, L, wanted, accepted) : Fit{false, L.lost};
            }
            I.at = wanted;
        }
        I.moved = false;
        I.pending = false;
        if (!L.ok) {
            I.state = "lost", I.why = L.lost, I.nearest.clear();
        } else {
            if (I.at.mode == Mode::Facade) I.at.anchor = L.anchor, I.at.anchorDir = L.anchorDir, I.at.span = L.span;
            I.landed = true, I.frame = L.frame, I.w = L.w, I.h = L.h, I.u0 = L.u0, I.u1 = L.u1;
            if (fit.ok) {
                I.state = "cut", I.why.clear(), I.nearest.clear();
            } else {
                I.state = "not cut";
                if (before.state != "not cut" || before.why != fit.why || before.moved) {
                    std::string hint;
                    I.nearest = nearestFit(doc, view, I.at, w, h, accepted, &hint);
                    if (I.nearest.empty()) I.nearest = hint;
                }
                I.why = fit.why;
            }
        }
        if (sketchMade && L.ok && fit.ok) {
            // Card 50C: cut and framed by the Sketch tool after the loop (into the host's model).
            I.sig = sketchSig(doc, *t, I, L);
            SketchJob j;
            j.id = cid, j.name = name, j.type = t, j.I = I, j.before = before, j.L = L;
            j.make = I.sig != before.sig || before.moved || sketchMoved.count(cid);
            jobs.push_back(std::move(j));
            accepted.push_back({I.outline(), L.frame.zaxis, name});
            cutSig += "sketch:" + I.sig + "|";
            continue;
        }
        if (I.state != before.state || I.why != before.why) {
            if (I.state == "lost") rep.notes.push_back(tr("%1 is lost: %2; it stays where it was and is not cut.", name, I.why));
            else if (I.state == "not cut")
                rep.notes.push_back(tr("%1 does not fit any more: %2; it is not cut.", name, I.why) +
                                    (I.nearest.empty() ? std::string() : " " + tr("Nearest that fits: %1.", I.nearest)));
            else if (before.state != "cut") rep.notes.push_back(tr("%1 fits again and is cut.", name));
        }
        if (sketchMade) I.inHost = false;  // not cut: its opening is not in the host
        std::unique_ptr<ON_Geometry> g;
        if (L.ok && !sketchMade) {
            I.sig = sigOf(doc, *t, kit, L, I.at);
            if ((I.sig != before.sig || before.moved) && !pending) {  // a baked one keeps the geometry it was made with
                g = buildComponent(view, L, I.at, kit);
                if (!g) rep.notes.push_back(tr("%1 could not be made.", name));
            }
        }
        const bool dataChanged = json::write(toJson(I)) != json::write(toJson(before));
        if (!g && dataChanged) g.reset(C->geometry->Duplicate());
        if (g) {
            setInstance(*g, I);
            if (doc.replace(cid, *g)) rep.rebuilt.push_back(cid);
        }
        if (L.ok && fit.ok && !sketchMade) {
            if (auto p = openingPrism(view, L, I.at, fit)) {
                prisms.push_back(std::move(p));
                accepted.push_back({I.outline(), L.frame.zaxis, name});
                cutSig += prismSig(L, fit, I.at);
            }
        }
    }
    H = doc.find(hid);
    const bool recut = formChanged || hostMoved || !hf || cutSig != hf->cutSig;
    bool anyMake = false;
    for (const SketchJob& j : jobs) anyMake = anyMake || j.make;
    // Card 50C: the Sketch windows and doors cut by the Sketch tool into the host's model, one after the other, each
    // framed as SketchWindow frames it; then the other components' prisms as ever.
    std::shared_ptr<const ON_Geometry> cutFrom = form;
    if (!jobs.empty() && (recut || anyMake)) {
        SketchModel m(std::max(doc.absoluteTolerance(), 1e-6), ON_PI / 180);
        const bool read = m.fromGeometry(*form);
        for (SketchJob& j : jobs) {
            SketchModel frame(m.tolerance(), m.angleTolerance());
            std::string why;
            const bool ok = read && sketchCut(doc, m, *j.type, j.I.sizes, j.L, frame, why);
            if (!ok) {
                j.I.state = "not cut", j.I.why = read ? why : std::string("the host is no Sketch model"), j.I.inHost = false;
                if (j.before.state != "not cut" || j.before.why != j.I.why) rep.notes.push_back(tr("%1 does not fit any more: %2; it is not cut.", j.name, j.I.why));
                cutSig += "x";
            } else {
                if (j.before.state != "cut") rep.notes.push_back(tr("%1 fits again and is cut.", j.name));
                j.I.inHost = true;
            }
            std::unique_ptr<ON_Geometry> g;
            if (ok && j.make) {
                auto gs = frame.toGeometry();
                if (!gs.empty() && gs[0]) {
                    g = std::move(gs[0]);
                    if (const Object* C = doc.find(j.id); C && C->geometry) {
                        ON_wString grp;
                        if (C->geometry->GetUserString(kSketchGroupKey, grp) && !grp.IsEmpty()) g->SetUserString(kSketchGroupKey, grp);
                    }
                } else {
                    ON_Polyline pl;  // Frame=No: the opening's outline stands for it
                    const ON_Plane& F = j.L.frame;
                    for (const auto& [u, vv] : {std::pair<double, double>{j.L.u0, 0}, {j.L.u1, 0}, {j.L.u1, j.L.h}, {j.L.u0, j.L.h}, {j.L.u0, 0}})
                        pl.Append(F.origin + u * F.xaxis + vv * F.yaxis);
                    g = std::make_unique<ON_PolylineCurve>(pl);
                }
            }
            const Object* C = doc.find(j.id);
            if (!C || !C->geometry) continue;
            if (!g && json::write(toJson(j.I)) != json::write(toJson(j.before))) g.reset(C->geometry->Duplicate());
            if (g) {
                setInstance(*g, j.I);
                if (doc.replace(j.id, *g)) rep.rebuilt.push_back(j.id);
            }
        }
        if (read && recut) {
            auto gs = m.toGeometry();
            if (!gs.empty() && gs[0]) cutFrom = std::shared_ptr<const ON_Geometry>(gs[0].release());
        }
    } else {
        for (SketchJob& j : jobs) {  // nothing to cut again: only what it says of itself may have changed
            const Object* C = doc.find(j.id);
            if (!C || !C->geometry || json::write(toJson(j.I)) == json::write(toJson(j.before))) continue;
            std::unique_ptr<ON_Geometry> g(C->geometry->Duplicate());
            setInstance(*g, j.I);
            if (doc.replace(j.id, *g)) rep.rebuilt.push_back(j.id);
        }
    }
    H = doc.find(hid);
    if (recut) {
        std::string why;
        std::unique_ptr<ON_Geometry> cut = cutForm(doc, *cutFrom, prisms, why);
        if (!cut) {
            rep.notes.push_back(tr("%1 could not be cut: %2.", hostName, why));
            cut.reset(form->Duplicate());
            cutSig = "uncut";
        }
        cut->CopyUserData(*H->geometry, ON_nil_uuid, ON_Object::UserDataConflictResolution::destination_object);
        dropHostForm(*cut);
        if (SketchModel::isSketch(*form)) {  // a Sketch host keeps its group mark
            ON_wString grp;
            if (H->geometry->GetUserString(kSketchGroupKey, grp) && !grp.IsEmpty()) cut->SetUserString(kSketchGroupKey, grp);
        }
        HostForm nf;
        nf.form.reset(form->Duplicate());
        dropHostForm(*nf.form);
        nf.print = printOf(*cut);
        nf.cutSig = cutSig;
        setHostForm(*cut, nf);
        historyKeep(hid);  // its history (ExtrudeCrv, Loft ...) still makes its form
        if (doc.replace(hid, *cut)) rep.recut.push_back(hid);
        else rep.notes.push_back(tr("%1 could not be cut: %2.", hostName, std::string("the cut is not valid")));
    }
    for (ObjectId c : comps)
        if (const Object* C = doc.find(c); C && C->geometry)
            if (auto I = instanceOf(*C->geometry)) showState(doc, c, I->state, I->why);
    cache.state = stateOf(doc, hid, comps);
    cache.types = typesOf(doc, comps);
}

}  // namespace

// ---------------------------------------------------------------- reading

bool isPlaced(const Object& o) { return o.geometry && instanceOf(*o.geometry).has_value(); }
bool isHost(const Object& o) { return o.geometry && hostFormOf(*o.geometry).has_value(); }

ObjectId hostOf(const Document& doc, const Object& o)
{
    if (auto i = o.geometry ? instanceOf(*o.geometry) : std::nullopt)
        if (const Object* h = A::byKey(doc, i->host)) return h->id;
    if (isArchOpening(o))
        if (auto d = A::dataOf(o))
            if (const Object* h = A::byKey(doc, d->params.str("host"))) return h->id;
    return 0;
}

std::vector<ObjectId> componentsOn(const Document& doc, ObjectId host)
{
    std::vector<ObjectId> out;
    const Object* h = doc.find(host);
    if (!h) return out;
    const std::string k = keyOf(*h);
    for (const Object& o : doc.objects()) {
        if (auto i = o.geometry ? instanceOf(*o.geometry) : std::nullopt; i && i->host == k) out.push_back(o.id);
        else if (isArchOpening(o))
            if (auto d = A::dataOf(o); d && d->params.str("host") == k) out.push_back(o.id);
    }
    return out;
}

std::shared_ptr<const ON_Geometry> formOf(const Object& host)
{
    if (auto f = host.geometry ? hostFormOf(*host.geometry) : std::nullopt) return f->form;
    return nullptr;
}

namespace {

// Card 50D: the type's name and kind beside its id (get_object, read_building).
void typeNamed(const Document& doc, Info& r)
{
    const Info* t = r.get("type");
    if (!t || t->kind != Info::Kind::Text) return;
    if (component::TypePtr T = component::find(&doc, t->text)) {
        r.set("type_name", Info::of(T->name));
        r.set("type_kind", Info::of(T->kind));
    }
}

}  // namespace

Info details(const Document& doc, const Object& o)
{
    if (isArchOpening(o)) {
        Info w = wallDetails(doc, o);
        if (w.kind == Info::Kind::Map) typeNamed(doc, w);
        return w;
    }
    auto i = o.geometry ? instanceOf(*o.geometry) : std::nullopt;
    if (!i) return Info();
    Info r = Info::mapOf();
    r.set("type", Info::of(i->type));
    typeNamed(doc, r);
    if (const Object* h = A::byKey(doc, i->host)) {
        Info hi = Info::mapOf();
        hi.set("id", Info::of(double(h->id)));
        if (!h->name.empty()) hi.set("name", Info::of(h->name));
        r.set("host", hi);
    } else {
        r.set("host", Info());
    }
    const Placement& a = i->at;
    r.set("mode", Info::of(modeName(a.mode)));
    if (a.mode == Mode::Facade) {
        r.set("s", Info::of(a.s));
        r.set("z", Info::of(a.z));
        r.set("piece", Info::of(a.piece));
        r.set("from", Info::of(fromName(a.from)));
        if (a.from == From::Corner) r.set("corner", Info::of(a.corner));
        else if (const Object* g = A::byKey(doc, a.axis)) r.set("axis", Info::of(g->name.empty() ? std::to_string(g->id) : g->name));
        if (!a.level.empty()) {
            const Object* L = A::byKey(doc, a.level);
            r.set("level", Info::of(L ? (L->name.empty() ? std::to_string(L->id) : L->name) : std::string("(gone)")));
        } else {
            r.set("level", Info::of("the host's base"));
        }
        if (a.anchor.IsValid()) r.set("measured_from", Info::of(a.anchor));
    } else if (a.mode == Mode::Plan) {
        r.set("x", Info::of(a.x));
        r.set("y", Info::of(a.y));
    } else {
        if (a.point.IsValid()) r.set("point", Info::of(a.point));
        r.set("normal", Info::of(a.normal));
    }
    r.set("panel", Info::of(panelName(a.panel)));
    r.set("width", Info::of(i->w));
    r.set("height", Info::of(i->h));
    if (a.depth > 0) r.set("depth", Info::of(a.depth));
    if (i->landed) {
        r.set("bottom_middle", Info::of(i->frame.origin));
        r.set("normal_now", Info::of(i->frame.zaxis));
        // Card 50D: the way it looks (N ... NW; up: the roof).
        const ON_3dVector& zn = i->frame.zaxis;
        r.set("facing", Info::of(zn.z > 0.5 ? std::string("up (roof)") : dn::arch::compass8(ON_2dVector(zn.x, zn.y))));
    }
    r.set("state", Info::of(i->state));
    if (!i->why.empty()) r.set("why", Info::of(i->why));
    if (!i->nearest.empty()) r.set("nearest", Info::of(i->nearest));
    r.set("change_with", Info::of("MoveComponent (select it): S= Z= DS= DZ= Level= Piece= From= Axis= X= Y= At= Panel= Width= Height="));
    return r;
}

namespace {

std::vector<const Object*> listed(const Document& doc, const std::vector<ObjectId>& only)
{
    std::vector<const Object*> out;
    for (const Object& o : doc.objects()) {
        if (!only.empty() && std::find(only.begin(), only.end(), o.id) == only.end()) continue;
        if (isPlaced(o) || isArchOpening(o)) out.push_back(&o);
    }
    return out;
}

}  // namespace

std::string listText(const Document& doc, const std::vector<ObjectId>& only)
{
    std::string s;
    for (const Object* o : listed(doc, only)) {
        const Info d = details(doc, *o);
        auto txt = [&](const char* k) {
            const Info* v = d.get(k);
            if (!v) return std::string();
            if (v->kind == Info::Kind::Text) return v->text;
            if (v->kind == Info::Kind::Number) return number(v->number);
            return v->json();
        };
        std::string line = "#" + std::to_string(o->id) + " " + labelOf(doc, *o) + " (" + txt("type") + ")";
        const Info* h = d.get("host");
        if (h && h->get("id")) line += " on #" + number(h->get("id")->number);
        line += ": " + txt("mode");
        if (txt("mode") == "facade") {
            line += " S=" + txt("s") + " Z=" + txt("z") + " piece " + txt("piece") + " from " + txt("from");
            if (d.get("level")) line += ", level " + txt("level");
        } else if (txt("mode") == "plan") {
            line += " X=" + txt("x") + " Y=" + txt("y");
        } else {
            line += " at " + txt("point");
        }
        line += ", " + txt("width") + " x " + txt("height") + ", " + txt("panel") + "; " + txt("state");
        if (d.get("why")) line += ": " + txt("why");
        if (d.get("nearest")) line += " (nearest that fits: " + txt("nearest") + ")";
        s += (s.empty() ? "" : "\n") + line;
    }
    return s.empty() ? std::string("No placed components.") : s;
}

std::string listJson(const Document& doc, const std::vector<ObjectId>& only)
{
    std::string s = "[";
    bool first = true;
    for (const Object* o : listed(doc, only)) {
        Info d = details(doc, *o);
        Info e = Info::mapOf();
        e.set("id", Info::of(double(o->id)));
        e.set("name", Info::of(labelOf(doc, *o)));
        for (auto& [k, v] : d.map) e.set(k, v);
        s += (first ? "" : ",") + e.json();
        first = false;
    }
    return s + "]";
}

// ---------------------------------------------------------------- placing and moving

namespace {

// Where a request says the component goes, read on the host (S and piece from a point, Z from the type's sill ...).
// False with `why` when it says too little.
bool resolveAt(const Document& doc, HostView& view, const Request& r, const component::Type& t, const Kit& kit, double w, double h, Placement& at,
               std::string& why)
{
    auto fail = [&why](std::string w2) {
        why = std::move(w2);
        return false;
    };
    at = r.at;
    at.span = -1;
    if (at.mode == Mode::Facade) {
        const component::Values vals = component::defaults(t, [&doc](double v) { return A::mm(doc, v); });
        if (!r.haveZ) {
            at.z = kit.door ? 0 : vals.get("sill", A::mm(doc, 900));
            if (r.near) {
                const double z0 = baseHeight(doc, view, at);
                if (r.near->z > z0 + at.z + h) at.z = r.near->z - z0 - h / 2;  // clicked higher up: its middle there
            }
        }
        if (!r.haveS) {
            if (!r.near) return fail("say where on the facade: S= (along it) and Z=, or At=x,y,z");
            const double zm = baseHeight(doc, view, at) + at.z + h / 2;
            const auto& ps = view.sectionAt(zm);
            if (ps.empty()) return fail("the host has no section at height " + number(zm));
            double best = 1e300;
            for (size_t i = 0; i < ps.size(); ++i) {
                double d = 0;
                ps[i].nearest(*r.near, &d);
                if (d < best) best = d, at.piece = int(i);
            }
            Placement zero = at;
            zero.s = 0, zero.span = -1;
            const Landing l0 = land(doc, view, zero, w, h);
            if (!l0.ok) return fail(l0.lost);
            const Piece& pc = ps[size_t(at.piece)];
            double s = pc.nearest(*r.near) - l0.from;
            if (pc.closed) {
                s = pc.wrap(s);
                if (at.from == From::Axis && s > pc.len / 2) s -= pc.len;
            }
            at.s = s;
        }
    } else if (at.mode == Mode::Plan) {
        if (!r.haveXY) {
            if (!r.near) return fail("say where in plan: X= Y=, or At=x,y");
            at.x = r.near->x, at.y = r.near->y;
        }
    } else {
        if (!r.near) return fail("say where: At=x,y,z (a point on or near the host)");
        ON_3dPoint on;
        ON_3dVector n;
        if (!view.nearest(*r.near, on, n)) return fail("the host has no nearest point");
        at.point = on, at.normal = n;
    }
    at.anchor = ON_3dPoint::UnsetPoint, at.anchorDir = ON_3dVector::ZeroVector;
    return true;
}

}  // namespace


Result place(Document& doc, const Request& r)
{
    const Object* H = doc.find(r.host);
    if (!H || !H->geometry) return refused("give the host: Host=<id>, or select it, or click it");
    if (isWall(*H)) return placeOnWall(doc, r, *H);
    if (A::isArch(*H)) return refused("a 35A " + A::kindNameOf(*H) + " is no host (35A walls, closed polysurfaces, extrusions and Sketch solids are)");
    if (isPlaced(*H)) return refused("a placed component is no host");
    std::string why;
    std::string typeId = r.type.empty() ? "arch-window" : r.type;
    if (!component::find(&doc, typeId))  // card 50C: a 49B alias names its type too ("gothic-window", "格扇")
        if (const std::string a = component::typeIdFor(&doc, typeId); !a.empty()) typeId = a;
    component::TypePtr t = component::find(&doc, typeId, &why);
    if (!t) return refused(why);
    Kit kit;
    if (!kitOf(doc, *t, r.sizes, kit, why)) return refused(why);
    double w = 0, h = 0;
    sizesOf(doc, *t, r.sizes, w, h);
    if (!(w > 0) || !(h > 0)) return refused("its width and height must be more than 0");
    const std::shared_ptr<const ON_Geometry> form = formNow(*H);
    HostView view(doc, *form);
    if (!view.ok()) return refused("that cannot be a host: " + view.why());
    Placement at;
    if (std::string w2; !resolveAt(doc, view, r, *t, kit, w, h, at, w2)) return refused(w2);
    at.anchor = ON_3dPoint::UnsetPoint, at.anchorDir = ON_3dVector::ZeroVector;
    const std::vector<Other> others = othersOn(doc, keyOf(*H), 0);
    Landing l = land(doc, view, at, w, h);
    if (!l.ok) return refused(l.lost);
    l.styleDepth = kit.style ? kit.styleD : 0;
    const Fit fit = check(view, l, at, others);
    if (!fit.ok) {
        std::string hint;
        std::string near = nearestFit(doc, view, at, w, h, others, &hint);
        if (near.empty()) near = hint;
        return refused(fit.why, near);
    }
    std::unique_ptr<ON_Geometry> g = buildComponent(view, l, at, kit);
    if (!g) return refused("the component could not be made");
    Instance I;
    I.type = t->id;
    I.sizes = r.sizes.isObject() ? r.sizes : json::Value::object();
    I.host = keyOf(*H);
    I.at = at;
    if (at.mode == Mode::Facade) I.at.anchor = l.anchor, I.at.anchorDir = l.anchorDir, I.at.span = l.span;
    I.landed = true, I.frame = l.frame, I.w = l.w, I.h = l.h, I.u0 = l.u0, I.u1 = l.u1;
    I.state = "cut";
    I.sig = sigOf(doc, *t, kit, l, I.at);
    setInstance(*g, I);
    const std::string hostName = labelOf(doc, *H);  // (H is not kept past adding)
    const ObjectId id = doc.add(*g);
    if (!id) return refused("the component's geometry is not valid");
    const Report rep = update(doc);
    Result res;
    res.ok = true;
    res.id = id;
    std::string where;
    if (at.mode == Mode::Facade)
        where = "facade S=" + number(at.s) + " Z=" + number(at.z) + " (piece " + std::to_string(at.piece) + " of " + std::to_string(l.pieces) +
                ", from " + (at.from == From::Axis ? std::string("its axis") : "corner " + std::to_string(at.corner)) + ")";
    else if (at.mode == Mode::Plan) where = "plan X=" + number(at.x) + " Y=" + number(at.y);
    else where = "point " + number(l.frame.origin.x) + "," + number(l.frame.origin.y) + "," + number(l.frame.origin.z);
    bool through = false;
    const double depth = cutDepth(view, l, at, through);
    res.said = t->name + " (" + t->id + ") placed on " + hostName + ": " + where + ", " + number(w) + " x " + number(h) + ", " + panelName(at.panel) +
               (kit.holeOnly ? std::string(", ") : std::string(" panel, ")) + (through ? "cut through " + number(depth) : "a recess " + number(depth) + " deep") + ".";
    if (const std::string s = rep.summary(); !s.empty()) res.said += " " + s;
    if (const Object* c = doc.find(id))
        if (auto i = instanceOf(*c->geometry); i && i->state != "cut") res.said += " " + i->why;
    return res;
}

Result move(Document& doc, ObjectId id, const json::Value& patch)
{
    const Object* C = doc.find(id);
    if (!C || !C->geometry) return refused("there is no object " + std::to_string(id));
    if (isArchOpening(*C)) return moveOnWall(doc, *C, patch);
    auto inst = instanceOf(*C->geometry);
    if (!inst) return refused(labelOf(doc, *C) + " is no placed component");
    const Object* H = A::byKey(doc, inst->host);
    if (!H) return refused("its host is gone");
    std::string why;
    component::TypePtr t = component::find(&doc, inst->type, &why);
    if (!t) return refused(why);
    Kit kit;
    if (!kitOf(doc, *t, inst->sizes, kit, why)) return refused(why);
    Instance I = *inst;
    for (const char* k : {"width", "height"})
        if (const json::Value* v = patch.get(k); v && v->isNumber()) I.sizes.set(k, *v);
    double w = 0, h = 0;
    sizesOf(doc, *t, I.sizes, w, h);
    const std::shared_ptr<const ON_Geometry> form = formNow(*H);
    HostView view(doc, *form);
    if (!view.ok()) return refused("the host " + view.why());
    Placement at = I.at;
    at.span = -1;
    static const std::set<std::string> known{"s", "z", "ds", "dz", "level", "from", "corner", "axis", "piece", "x", "y", "dx", "dy", "point", "panel",
                                             "depth", "corner_gap", "width", "height", "reach", "turn"};
    for (const auto& [k, v] : patch.fields)
        if (!known.count(k)) return refused(k + " is no part of a placement");
    if (const json::Value* v = patch.get("level"); v && v->isString()) {
        const double before = baseHeight(doc, view, at);
        at.level = v->s;
        if (!patch.get("z")) at.z += before - baseHeight(doc, view, at);  // the same height
    }
    if (patch.get("s")) at.s = patch.num("s");
    if (patch.get("z")) at.z = patch.num("z");
    at.s += patch.num("ds", 0), at.z += patch.num("dz", 0);
    if (patch.get("from")) at.from = patch.str("from") == "axis" ? From::Axis : From::Corner, at.anchor = ON_3dPoint::UnsetPoint, at.anchorDir = ON_3dVector::ZeroVector;
    if (patch.get("corner")) at.corner = int(patch.num("corner")), at.anchor = ON_3dPoint::UnsetPoint, at.anchorDir = ON_3dVector::ZeroVector;
    if (patch.get("axis")) at.axis = patch.str("axis"), at.anchor = ON_3dPoint::UnsetPoint, at.anchorDir = ON_3dVector::ZeroVector;
    if (patch.get("piece")) at.piece = int(patch.num("piece"));
    if (patch.get("x")) at.x = patch.num("x");
    if (patch.get("y")) at.y = patch.num("y");
    at.x += patch.num("dx", 0), at.y += patch.num("dy", 0);
    if (patch.get("panel")) at.panel = patch.str("panel") == "follow" ? Panel::Follow : Panel::Flat;
    if (patch.get("depth")) at.depth = patch.num("depth");
    if (patch.get("corner_gap")) at.cornerGap = patch.num("corner_gap");
    if (patch.get("reach")) at.reach = patch.num("reach");
    if (patch.get("turn")) at.turn = patch.num("turn");
    if (const json::Value* p = patch.get("point"); p && p->isArray() && p->items.size() == 3) {
        ON_3dPoint on;
        ON_3dVector n;
        if (!view.nearest(ON_3dPoint(p->items[0].n, p->items[1].n, p->items[2].n), on, n)) return refused("the host has no nearest point");
        at.point = on, at.normal = n;
    }
    const std::vector<Other> others = othersOn(doc, I.host, id);
    const Landing l = land(doc, view, at, w, h);
    if (!l.ok) return refused(l.lost);
    const Fit fit = check(view, l, at, others);
    if (!fit.ok) {
        std::string hint;
        std::string near = nearestFit(doc, view, at, w, h, others, &hint);
        if (near.empty()) near = hint;
        return refused(fit.why, near);
    }
    I.at = at;
    if (at.mode == Mode::Facade) I.at.anchor = l.anchor, I.at.anchorDir = l.anchorDir, I.at.span = l.span;
    I.moved = false;
    I.sig.clear();  // made again
    std::unique_ptr<ON_Geometry> g(C->geometry->Duplicate());
    setInstance(*g, I);
    if (!doc.replace(id, *g)) return refused("it could not be changed");
    const Report rep = update(doc);
    Result res;
    res.ok = true;
    res.id = id;
    std::string where = at.mode == Mode::Facade ? "S=" + number(at.s) + " Z=" + number(at.z) + " piece " + std::to_string(at.piece)
                        : at.mode == Mode::Plan ? "X=" + number(at.x) + " Y=" + number(at.y)
                                                : "point " + number(l.frame.origin.x) + "," + number(l.frame.origin.y) + "," + number(l.frame.origin.z);
    res.said = labelOf(doc, *doc.find(id)) + " moved: " + where + ", " + number(w) + " x " + number(h) + ", " + panelName(at.panel) + ".";
    if (const std::string s = rep.summary(); !s.empty()) res.said += " " + s;
    return res;
}

Result locate(const Document& doc, ObjectId id, const ON_3dPoint& P, json::Value& patch)
{
    const Object* C = doc.find(id);
    if (!C || !C->geometry) return refused("there is no object " + std::to_string(id));
    if (isArchOpening(*C)) {
        AD::Model m = AD::readModel(doc, false);
        AD::resolve(m);
        const auto it = m.byKey.find(keyOf(*C));
        for (const AD::OpeningR& op : m.openings)
            if (it != m.byKey.end() && op.item == it->second && op.wall >= 0) {
                const AD::WallR& W = m.walls[size_t(op.wall)];
                double s = (ON_2dPoint(P.x, P.y) - W.a) * W.d;
                if (const std::string axis = AD::str(m.items[op.item].d, "axis"); !axis.empty())
                    if (auto x = axisAlong(doc, axis, W)) s -= *x;
                patch.set("s", json::Value::number(s));
                Result r;
                r.ok = true, r.id = id;
                return r;
            }
        return refused("it is not in a wall");
    }
    auto I = instanceOf(*C->geometry);
    if (!I) return refused(labelOf(doc, *C) + " is no placed component");
    const Object* H = A::byKey(doc, I->host);
    if (!H) return refused("its host is gone");
    const std::shared_ptr<const ON_Geometry> form = formNow(*H);
    HostView view(doc, *form);
    if (!view.ok()) return refused("the host " + view.why());
    const double h = I->h > 0 ? I->h : 0;
    Placement at = I->at;
    if (const json::Value* z = patch.get("z"); z && z->isNumber()) at.z = z->n;
    const double zm = baseHeight(doc, view, at) + at.z + h / 2;
    const auto& ps = view.sectionAt(zm);
    if (ps.empty()) return refused("the host has no section at height " + number(zm));
    double best = 1e300;
    for (size_t i = 0; i < ps.size(); ++i) {
        double d = 0;
        ps[i].nearest(P, &d);
        if (d < best) best = d, at.piece = int(i);
    }
    Placement zero = at;
    zero.s = 0, zero.span = -1;
    const Landing l0 = land(doc, view, zero, I->w, h);
    if (!l0.ok) return refused(l0.lost);
    const Piece& pc = ps[size_t(at.piece)];
    double s = pc.nearest(P) - l0.from;
    if (pc.closed) {
        s = pc.wrap(s);
        if (at.from == From::Axis && s > pc.len / 2) s -= pc.len;
    }
    patch.set("s", json::Value::number(s));
    patch.set("piece", json::Value::number(at.piece));
    Result r;
    r.ok = true, r.id = id;
    return r;
}

// ---------------------------------------------------------------- card 50C: adopting, changing the type, releasing

namespace {

// A type by its id or a 49B alias, from the document's types and the library.
component::TypePtr typeNamed(const Document& doc, const std::string& name, std::string* why)
{
    if (component::TypePtr t = component::find(&doc, name)) return t;
    if (const std::string a = component::typeIdFor(&doc, name); !a.empty())
        if (component::TypePtr t = component::find(&doc, a)) return t;
    return component::find(&doc, name, why);
}

}  // namespace

void markPending(ON_Geometry& g, const std::string& hostKey, const std::string& type, const json::Value& sizes, const ON_Plane& frame, double w,
                 double h, double depth, const ON_Geometry* host)
{
    Instance I;
    I.type = type;
    I.sizes = sizes.isObject() ? sizes : json::Value::object();
    I.host = hostKey;
    I.at.mode = Mode::Facade;
    I.at.cornerGap = 0;
    I.at.depth = depth;
    I.landed = true, I.frame = frame, I.w = w, I.h = h, I.u0 = -w / 2, I.u1 = w / 2;
    I.state = "cut";
    I.pending = true;
    if (hostKey.empty() && host) I.hostPrint = printOf(*host);
    setInstance(g, I);
}

bool placeable(const Document& doc, const std::string& type, std::string* why)
{
    std::string w;
    component::TypePtr t = typeNamed(doc, type, &w);
    Kit kit;
    if (t && kitOf(doc, *t, kit, w)) return true;
    if (why) *why = w;
    return false;
}

Result adopt(Document& doc, ObjectId host, const ON_Geometry* form, ObjectId comp, const std::string& type, const json::Value& sizes,
             const ON_Plane& frame, double w, double h, const Placement& hint)
{
    const Object* H = doc.find(host);
    const Object* C = doc.find(comp);
    if (!H || !H->geometry || !C || !C->geometry) return refused("the host or the component is gone");
    std::string why;
    component::TypePtr t = typeNamed(doc, type, &why);
    if (!t) return refused(why);
    Kit kit;
    if (!kitOf(doc, *t, sizes, kit, why)) return refused(why);
    // The host's uncut form: its own record (it already holds components), else what the caller cut, else itself.
    std::shared_ptr<const ON_Geometry> f;
    if (auto hf = hostFormOf(*H->geometry)) f = hf->form;
    else if (form) f.reset(form->Duplicate());
    else f = H->geometry;
    if (!f) return refused("the host has no form");
    HostView view(doc, *f);
    if (!view.ok()) return refused("that cannot be a host: " + view.why());
    Instance I;
    I.type = t->id;
    I.sizes = sizes.isObject() ? sizes : json::Value::object();
    I.host = keyOf(*H);
    I.at = hint;
    I.landed = true, I.frame = frame, I.w = w, I.h = h, I.u0 = -w / 2, I.u1 = w / 2;
    const Placement at = fromFrame(doc, view, I, w, h);
    Landing L = land(doc, view, at, w, h);
    if (!L.ok) return refused(L.lost);
    L.styleDepth = kit.style ? kit.styleD : 0;
    I.at = at;
    if (at.mode == Mode::Facade) I.at.anchor = L.anchor, I.at.anchorDir = L.anchorDir, I.at.span = L.span;
    I.frame = L.frame, I.w = L.w, I.h = L.h, I.u0 = L.u0, I.u1 = L.u1;
    I.state = "cut";
    const bool sketchMade = viaSketch(*t) && SketchModel::isSketch(*f) && form != nullptr;
    I.inHost = sketchMade;
    I.sig = sketchMade ? sketchSig(doc, *t, I, L) : sigOf(doc, *t, kit, L, I.at);
    std::unique_ptr<ON_Geometry> cg(C->geometry->Duplicate());
    setInstance(*cg, I);
    if (!doc.replace(comp, *cg)) return refused("the component could not be changed");
    // The host: its form kept, its print the geometry it has now; what it was cut by, as the update writes it, when
    // every component on it is a Sketch window (so it is not cut again).
    std::vector<ObjectId> comps = componentsOn(doc, host);
    std::sort(comps.begin(), comps.end());
    std::string cutSig;
    bool known = true;
    for (ObjectId c : comps) {
        const Object* o = doc.find(c);
        auto i = o && o->geometry ? instanceOf(*o->geometry) : std::nullopt;
        if (!i || !i->inHost || i->state != "cut") {
            known = false;
            continue;
        }
        cutSig += "sketch:" + i->sig + "|";
    }
    H = doc.find(host);
    if (form || hostFormOf(*H->geometry)) {
        std::unique_ptr<ON_Geometry> hg(H->geometry->Duplicate());
        HostForm nf;
        nf.form.reset(f->Duplicate());
        dropHostForm(*nf.form);
        nf.print = printOf(*hg);
        nf.cutSig = known ? cutSig : std::string("adopted");
        setHostForm(*hg, nf);
        historyKeep(host);
        if (!doc.replace(host, *hg)) return refused("the host could not be changed");
    }
    // Nothing to do at the step's end: the geometry is as the tool made it.
    if (known) {
        auto& cache = seen()[{&doc, host}];
        cache.state = stateOf(doc, host, comps);
        cache.types = typesOf(doc, comps);
    }
    Result res;
    res.ok = true;
    res.id = comp;
    std::string where;
    if (at.mode == Mode::Facade)
        where = "S=" + number(at.s) + " Z=" + number(at.z) + " (piece " + std::to_string(at.piece) + ", from corner " + std::to_string(at.corner) + ")";
    else if (at.mode == Mode::Plan) where = "X=" + number(at.x) + " Y=" + number(at.y);
    else where = "point " + number(L.frame.origin.x) + "," + number(L.frame.origin.y) + "," + number(L.frame.origin.z);
    res.said = labelOf(doc, *doc.find(comp)) + " (" + t->id + ") is placed on " + labelOf(doc, *doc.find(host)) + ": " + where + ".";
    return res;
}

Result setType(Document& doc, ObjectId id, const std::string& type, const json::Value& values)
{
    const Object* C = doc.find(id);
    if (!C || !C->geometry) return refused("there is no object " + std::to_string(id));
    auto inst = instanceOf(*C->geometry);
    if (!inst) return refused(labelOf(doc, *C) + " is no placed component (35A doors and windows change type with ArchSet Type=)");
    std::string why;
    component::TypePtr t = typeNamed(doc, type.empty() ? inst->type : type, &why);
    if (!t) return refused(why);
    Instance I = *inst;
    // Its own values: kept where the new type has them (and width, height), changed as given.
    json::Value sizes = json::Value::object();
    for (const auto& [k, v] : I.sizes.fields)
        if (k == "width" || k == "height" || t->param(k)) sizes.set(k, v);
    for (const auto& [k, v] : values.fields) {
        if (k != "width" && k != "height" && !t->param(k)) return refused(t->id + " has no parameter " + k);
        sizes.set(k, v);
    }
    Kit kit;
    if (!kitOf(doc, *t, sizes, kit, why)) return refused(why);
    const std::string was = I.type;
    I.type = t->id;
    I.sizes = sizes;
    I.sig.clear();
    I.inHost = false;  // cut again from the host's form
    std::unique_ptr<ON_Geometry> g(C->geometry->Duplicate());
    setInstance(*g, I);
    if (!doc.replace(id, *g)) return refused("it could not be changed");
    const Report rep = update(doc);
    Result res;
    res.ok = true;
    res.id = id;
    res.said = labelOf(doc, *doc.find(id)) + ": type " + was + " -> " + t->id + ".";
    if (const std::string s = rep.summary(); !s.empty()) res.said += " " + s;
    if (const Object* c = doc.find(id))
        if (auto i = instanceOf(*c->geometry); i && i->state != "cut") res.said += " " + i->why;
    return res;
}

int release(Document& doc, const std::vector<ObjectId>& ids)
{
    std::set<ObjectId> hosts, loose;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        if (isPlaced(*o)) {
            if (const ObjectId h = hostOf(doc, *o)) hosts.insert(h);
            else loose.insert(id);
        } else if (isHost(*o)) {
            hosts.insert(id);
        }
    }
    int n = 0;
    auto plain = [&](ObjectId id) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) return;
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        dropInstance(*g);
        dropHostForm(*g);
        if (doc.replace(id, *g)) ++n;
    };
    for (ObjectId h : hosts) {
        for (ObjectId c : componentsOn(doc, h))
            if (const Object* o = doc.find(c); o && isPlaced(*o)) plain(c);
        plain(h);
        seen().erase({&doc, h});
    }
    for (ObjectId c : loose) plain(c);
    return n;
}

// ---------------------------------------------------------------- card 50C: placing on geometry (arch.place)

OnGeometry placeOn(const Document& doc, const ON_Geometry& hostGeom, const std::vector<Request>& requests,
                   const std::function<component::TypePtr(const std::string&)>& types)
{
    OnGeometry out;
    std::shared_ptr<const ON_Geometry> form(hostGeom.Duplicate());
    HostView view(doc, *form);
    if (!view.ok()) {
        out.why = "that cannot be a host: " + view.why();
        out.host.reset(hostGeom.Duplicate());
        return out;
    }
    out.ok = true;
    const bool sketchHost = SketchModel::isSketch(*form);
    std::vector<Other> accepted;
    std::vector<std::unique_ptr<ON_Brep>> prisms;
    struct Job {
        size_t at;
        component::TypePtr t;
        json::Value sizes;
        Landing L;
    };
    std::vector<Job> jobs;
    for (size_t k = 0; k < requests.size(); ++k) {
        const Request& r = requests[k];
        Made m;
        std::string why;
        const std::string name = r.type.empty() ? std::string("arch-window") : r.type;
        component::TypePtr t = types ? types(name) : nullptr;
        if (!t) t = typeNamed(doc, name, &why);
        Kit kit;
        double w = 0, h = 0;
        Placement at;
        if (!t) {
            m.why = why.empty() ? "there is no component type " + name : why;
        } else if (!kitOf(doc, *t, r.sizes, kit, why)) {
            m.why = why;
        } else {
            sizesOf(doc, *t, r.sizes, w, h);
            if (!(w > 0) || !(h > 0)) m.why = "its width and height must be more than 0";
            else if (!resolveAt(doc, view, r, *t, kit, w, h, at, why)) m.why = why;
        }
        if (m.why.empty()) {
            Landing L = land(doc, view, at, w, h);
            L.styleDepth = kit.style ? kit.styleD : 0;
            const Fit fit = L.ok ? check(view, L, at, accepted) : Fit{false, L.lost};
            if (!fit.ok) {
                m.why = fit.why;
                if (L.ok) {
                    std::string hint;
                    m.nearest = nearestFit(doc, view, at, w, h, accepted, &hint);
                    if (m.nearest.empty()) m.nearest = hint;
                }
            } else {
                if (at.mode == Mode::Facade) at.anchor = L.anchor, at.anchorDir = L.anchorDir, at.span = L.span;
                m.ok = true, m.at = at, m.w = L.w, m.h = L.h, m.frame = L.frame;
                accepted.push_back({std::vector<ON_3dPoint>{L.frame.origin + L.u0 * L.frame.xaxis, L.frame.origin + L.u1 * L.frame.xaxis,
                                                            L.frame.origin + L.u1 * L.frame.xaxis + L.h * L.frame.yaxis,
                                                            L.frame.origin + L.u0 * L.frame.xaxis + L.h * L.frame.yaxis},
                                    L.frame.zaxis, "component " + std::to_string(k)});
                if (sketchHost && viaSketch(*t)) {
                    jobs.push_back({k, t, r.sizes, L});
                } else {
                    m.geometry = buildComponent(view, L, at, kit);
                    if (auto p = openingPrism(view, L, at, fit)) prisms.push_back(std::move(p));
                }
                m.said = t->id + (at.mode == Mode::Facade ? " at S=" + number(at.s) + " Z=" + number(at.z)
                                  : at.mode == Mode::Plan ? " at X=" + number(at.x) + " Y=" + number(at.y)
                                                          : std::string(" at a point"));
            }
        }
        out.made.push_back(std::move(m));
    }
    std::shared_ptr<const ON_Geometry> cutFrom = form;
    if (!jobs.empty()) {
        SketchModel sm(std::max(doc.absoluteTolerance(), 1e-6), ON_PI / 180);
        if (sm.fromGeometry(*form)) {
            for (const Job& j : jobs) {
                SketchModel frame(sm.tolerance(), sm.angleTolerance());
                std::string why;
                Made& m = out.made[j.at];
                if (!sketchCut(doc, sm, *j.t, j.sizes, j.L, frame, why)) {
                    m.ok = false, m.why = why;
                    continue;
                }
                auto gs = frame.toGeometry();
                if (!gs.empty() && gs[0]) m.geometry = std::move(gs[0]);
            }
            auto gs = sm.toGeometry();
            if (!gs.empty() && gs[0]) cutFrom = std::shared_ptr<const ON_Geometry>(gs[0].release());
        }
    }
    std::string why;
    out.host = cutForm(doc, *cutFrom, prisms, why);
    if (!out.host) {
        out.why = "the host could not be cut: " + why;
        out.host.reset(cutFrom->Duplicate());
    }
    dropHostForm(*out.host);
    return out;
}

// ---------------------------------------------------------------- the step's update

Report update(Document& doc)
{
    Report rep;
    if (g_busy) return rep;
    Busy busy;
    // Card 50C: components baked with their host's print, not its id: the object that has that geometry is the host.
    {
        std::vector<ObjectId> orphans;
        for (const Object& o : doc.objects())
            if (o.geometry)
                if (auto i = instanceOf(*o.geometry); i && i->pending && i->host.empty()) orphans.push_back(o.id);
        if (!orphans.empty()) {
            std::vector<std::pair<std::string, std::vector<ON_3dPoint>>> prints;
            for (const Object& o : doc.objects())
                if (o.geometry && !isPlaced(o) && !A::isArch(o) && (ON_Brep::Cast(o.geometry.get()) || ON_Extrusion::Cast(o.geometry.get())))
                    prints.push_back({keyOf(o), printOf(*o.geometry)});
            const double tol = std::max(doc.absoluteTolerance() * 10, A::mm(doc, 0.01));
            int plain = 0;
            for (ObjectId id : orphans) {
                const Object* o = doc.find(id);
                Instance I = *instanceOf(*o->geometry);
                std::string found;
                for (const auto& [k, pr] : prints)  // the oldest that has it (a copy baked with it comes later)
                    if (found.empty() && samePrint(pr, I.hostPrint, tol)) found = k;
                std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
                if (found.empty()) {
                    dropInstance(*g);
                    ++plain;
                } else {
                    I.host = found;
                    I.hostPrint.clear();
                    setInstance(*g, I);
                }
                doc.replace(id, *g);
            }
            if (plain) rep.notes.push_back(tr("%1 components were baked as plain geometry: the mass they were made on is not in the model.", std::to_string(plain)));
        }
    }
    std::map<std::string, std::vector<ObjectId>> byHost;
    std::map<std::string, ObjectId> hostIds;
    for (const Object& o : doc.objects()) {
        if (!o.geometry) continue;
        if (auto i = instanceOf(*o.geometry)) byHost[i->host].push_back(o.id);
        if (hostFormOf(*o.geometry)) byHost[keyOf(o)], hostIds[keyOf(o)] = o.id;
    }
    if (byHost.empty()) return rep;
    for (auto& [hk, comps] : byHost) {
        const Object* H = A::byKey(doc, hk);
        if (!H) {
            std::string names;
            for (ObjectId c : comps)
                if (const Object* o = doc.find(c)) names += (names.empty() ? "" : ", ") + labelOf(doc, *o);
            for (ObjectId c : comps) doc.remove(c), rep.removed.push_back(c);
            if (!comps.empty()) rep.notes.push_back(tr("%1 went with their host (it was deleted).", names));
            continue;
        }
        updateHost(doc, H->id, comps, rep);
    }
    return rep;
}

namespace {

// Card 50B: a host whose openings were just cut into its form (its own record of it, not moved since, its print the
// geometry's) keeps its construction history: its parents still make its form.
const bool kKeepHistory = (setHistoryKeepTest([](const ON_Geometry& g) {
                               const auto f = hostFormOf(g);
                               return f && !f->moved && samePrint(printOf(g), f->print, 1e-9);
                           }),
                           true);

// At the end of every undo step: hosts and components follow each other, in the same step.
const bool kStepHook = addStepEndHook([](Document& doc) {
    const Report r = update(doc);
    for (const auto& n : r.notes) stepMessage(n);
    if (!r.recut.empty() && r.notes.empty())
        stepMessage(tr("Components: %1 cut again.", std::to_string(r.recut.size()) + (r.recut.size() == 1 ? " host" : " hosts")));
}, StepPass::Placement);

}  // namespace

}  // namespace dn::place
