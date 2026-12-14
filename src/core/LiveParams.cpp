// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62C: live parameters, links, drivers and constraints (core/LiveParams.h).
#include "core/LiveParams.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>

#include "core/Blocks.h"
#include "core/DesignOptions.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/Modifiers.h"
#include "core/NamedItems.h"
#include "core/ObjectDesign.h"
#include "core/PartNames.h"
#include "core/Tr.h"
#include "core/nodes/Expression.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeGraph.h"

namespace dn::live {

namespace {

namespace json = dn::json;

bool fail(std::string* why, const std::string& msg)
{
    if (why) *why = msg;
    return false;
}

std::string num(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

std::string uuidText(const ON_UUID& u)
{
    char buf[64] = {0};
    ON_UuidToString(u, buf);
    return buf;
}

ON_UUID uuidOf(const std::string& s) { return s.empty() ? ON_nil_uuid : ON_UuidFromString(s.c_str()); }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

json::Value point3(const ON_3dPoint& p)
{
    json::Value a = json::Value::array();
    for (int k = 0; k < 3; ++k) a.push(json::Value::number(p[k]));
    return a;
}

ON_3dPoint point3Of(const json::Value* v, const ON_3dPoint& fallback)
{
    if (!v || !v->isArray() || v->items.size() < 3) return fallback;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items[2].n);
}

json::Value planeJson(const ON_Plane& p)
{
    json::Value a = json::Value::array();
    for (const ON_3dPoint& q : {p.origin, ON_3dPoint(p.xaxis), ON_3dPoint(p.yaxis)})
        for (int k = 0; k < 3; ++k) a.push(json::Value::number(q[k]));
    return a;
}

ON_Plane planeOf(const json::Value* v)
{
    if (!v || !v->isArray() || v->items.size() < 9) return ON_Plane::World_xy;
    auto at = [&](int i) { return ON_3dPoint(v->items[size_t(i)].n, v->items[size_t(i + 1)].n, v->items[size_t(i + 2)].n); };
    ON_Plane p(at(0), ON_3dVector(at(3)), ON_3dVector(at(6)));
    return p.IsValid() ? p : ON_Plane::World_xy;
}

TargetKind targetKindOf(const std::string& s)
{
    const std::string t = lower(s);
    if (t == "history") return TargetKind::History;
    if (t == "slider") return TargetKind::Slider;
    if (t == "transform") return TargetKind::Transform;
    return TargetKind::Modifier;
}

const Object* objectOf(const Document& doc, const ON_UUID& u) { return ON_UuidIsNil(u) ? nullptr : doc.findUuid(u); }

std::string objectWords(const Document& doc, const ON_UUID& u)
{
    const Object* o = objectOf(doc, u);
    if (!o) return "a deleted object";
    return "object " + std::to_string(o->id) + (o->name.empty() ? std::string() : " '" + o->name + "'");
}

// ---- the node graph's sliders -------------------------------------------------------------------------------------------

std::optional<double> numberOf(const nodes::Data& d)
{
    for (const nodes::Value& v : d) {
        if (const double* x = v.asNumber()) return *x;
        if (const long long* i = v.asInteger()) return double(*i);
        if (const bool* b = v.asBoolean()) return *b ? 1.0 : 0.0;
    }
    return std::nullopt;
}

SliderGet& sliderGet()
{
    static SliderGet g;
    return g;
}
SliderSet& sliderSet()
{
    static SliderSet s;
    return s;
}

std::optional<double> getSlider(const Document& doc, const std::string& name)
{
    if (sliderGet()) return sliderGet()(doc, name);
    return sliderValueInGraph(doc.nodeGraph(), name);
}

bool putSlider(Document& doc, const std::string& name, double value, std::string& why)
{
    if (sliderSet()) return sliderSet()(doc, name, value, why);
    return setSliderInDocument(doc, name, value, why);
}

// ---- transforms ---------------------------------------------------------------------------------------------------------

ON_3dPoint toWorld(const ON_Plane& f, const ON_3dPoint& local) { return f.origin + local.x * f.xaxis + local.y * f.yaxis + local.z * f.zaxis; }
ON_3dPoint toLocal(const ON_Plane& f, const ON_3dPoint& world)
{
    const ON_3dVector d = world - f.origin;
    return ON_3dPoint(d * f.xaxis, d * f.yaxis, d * f.zaxis);
}

bool nearIdentity(const ON_Xform& xf)
{
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            if (std::abs(xf.m_xform[i][j] - (i == j ? 1.0 : 0.0)) > 1e-12) return false;
    return true;
}

bool transformObject(Document& doc, ObjectId id, const ON_Xform& xf)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return false;
    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
    if (!g || !g->Transform(xf)) return false;
    return doc.replace(id, *g, &xf);
}

ON_Xform rotationBetween(const ON_3dVector& from, const ON_3dVector& to, const ON_3dPoint& about)
{
    ON_3dVector a = from, b = to;
    if (!a.Unitize() || !b.Unitize()) return ON_Xform::IdentityTransformation;
    const double c = std::clamp(a * b, -1.0, 1.0);
    if (c > 1 - 1e-15) return ON_Xform::IdentityTransformation;
    ON_3dVector axis = ON_CrossProduct(a, b);
    if (axis.Length() < 1e-12) {  // opposite: half a turn about any axis across
        axis.PerpendicularTo(a);
        axis.Unitize();
    }
    ON_Xform r;
    r.Rotation(std::acos(c), axis, about);
    return r;
}

// The value a transform target stands for now.
std::optional<double> transformValue(const Object& o, const Target& t, std::string* why)
{
    const std::string k = lower(t.key);
    if (k == "x" || k == "y" || k == "z") return toWorld(o.frame, t.pivot)[k[0] - 'x'];
    if (k == "rotate" || k == "scale") return t.last;
    return fail(why, "unknown transform value '" + t.key + "' (x, y, z, rotate, scale)"), std::nullopt;
}

// Puts the target at `v`: false with why when it cannot; `changed` when something moved.
bool applyTarget(Document& doc, Target& t, double v, bool& changed, std::string& why)
{
    changed = false;
    if (!std::isfinite(v)) return why = "the expression's value is not a finite number", false;
    if (t.kind == TargetKind::Slider) {
        const auto now = getSlider(doc, t.key);
        if (now && *now == v) return true;
        if (!putSlider(doc, t.key, v, why)) return false;
        changed = true;
        return true;
    }
    const Object* o = objectOf(doc, t.object);
    if (!o) return why = "its object is gone", false;
    const ObjectId id = o->id;
    switch (t.kind) {
    case TargetKind::Modifier: {
        const auto now = stackNumber(*o, t.key, &why);
        if (!now) return false;
        if (*now == v) return true;
        if (!setStackNumber(doc, id, t.key, v, &why)) return false;
        changed = true;
        return true;
    }
    case TargetKind::History: {
        const HistoryRecord* r = historyOf(*o);
        if (!r) return why = "object " + std::to_string(id) + " has no construction history any more", false;
        const auto it = r->values.find(t.key);
        if (it == r->values.end()) return why = "its history has no value '" + t.key + "'", false;
        if (it->second == v) return true;
        if (setHistoryValue(doc, id, t.key, v, &why) == 0) return false;
        changed = true;
        return true;
    }
    case TargetKind::Transform: {
        const std::string k = lower(t.key);
        const ON_3dPoint pivot = toWorld(o->frame, t.pivot);
        ON_Xform xf = ON_Xform::IdentityTransformation;
        if (k == "x" || k == "y" || k == "z") {
            ON_3dVector d(0, 0, 0);
            d[k[0] - 'x'] = v - pivot[k[0] - 'x'];
            if (d.Length() == 0) return true;
            xf = ON_Xform::TranslationTransformation(d);
        } else if (k == "rotate") {
            if (v == t.last) return true;
            const ON_3dVector axis = t.axis == 0 ? o->frame.xaxis : t.axis == 1 ? o->frame.yaxis : o->frame.zaxis;
            xf.Rotation((v - t.last) * ON_PI / 180.0, axis, pivot);
        } else if (k == "scale") {
            if (v == t.last) return true;
            if (!(v > 0) || !(t.last > 0)) return why = "a scale must be above 0", false;
            xf = ON_Xform::ScaleTransformation(pivot, v / t.last);
        } else {
            return why = "unknown transform value '" + t.key + "'", false;
        }
        if (!transformObject(doc, id, xf)) return why = "object " + std::to_string(id) + " could not be moved", false;
        if (k == "rotate" || k == "scale") t.last = v;
        // The pivot stays where it was in the world for a turn or a scale (it is their centre); its place in the frame is
        // taken again (a scale changes it).
        if (const Object* after = doc.find(id); after && k == "scale") t.pivot = toLocal(after->frame, pivot);
        changed = true;
        return true;
    }
    case TargetKind::Slider: break;
    }
    return false;
}

// Object geometry by id, to see what a step changed.
std::map<ObjectId, const ON_Geometry*> snapshot(const Document& doc)
{
    std::map<ObjectId, const ON_Geometry*> m;
    for (const Object& o : doc.objects()) m[o.id] = o.geometry.get();
    return m;
}

void changedSince(const Document& doc, const std::map<ObjectId, const ON_Geometry*>& before, Report* r)
{
    if (!r) return;
    for (const Object& o : doc.objects()) {
        const auto it = before.find(o.id);
        if (it == before.end() || it->second != o.geometry.get())
            if (std::find(r->changed.begin(), r->changed.end(), o.id) == r->changed.end()) r->changed.push_back(o.id);
    }
}

// An undo step of our own when none is open.
struct Step {
    Document& doc;
    bool own = false;
    Step(Document& d, const std::string& name) : doc(d)
    {
        own = !doc.recording();
        if (own) doc.beginUndo(name);
    }
    void finish(bool ok)
    {
        if (!own) return;
        own = false;
        if (ok) doc.endUndo();
        else doc.cancelUndo();
    }
    ~Step() { finish(false); }
};

// Applies every link of `s` with the values `e`; links' `last` and pivots updated in `s`.
int applyLinks(Document& doc, Set& s, const Evaluated& e, Report* r)
{
    int n = 0;
    for (Link& l : s.links) {
        std::string w;
        const auto v = nodes::evaluateExpression(l.expr, e.values, &w);
        if (!v) {
            if (r) r->problems.push_back(l.id + " (" + targetWords(doc, l.target) + "): " + w);
            continue;
        }
        bool changed = false;
        if (!applyTarget(doc, l.target, *v, changed, w)) {
            if (r) r->problems.push_back(l.id + " (" + targetWords(doc, l.target) + "): " + w);
            continue;
        }
        if (changed) {
            ++n;
            if (r) r->notes.push_back(l.id + ": " + targetWords(doc, l.target) + " = " + num(*v));
        }
    }
    return n;
}

// The set given its new values and every link applied, in one step. Refused (nothing changed) when it does not evaluate.
bool commit(Document& doc, Set s, const std::string& stepName, std::string* why, Report* r)
{
    const Evaluated e = evaluate(s);
    if (!e.ok) return fail(why, e.error);
    for (Param& p : s.params) p.value = e.values.at(p.name);
    const auto before = snapshot(doc);
    Step step(doc, stepName);
    applyLinks(doc, s, e, r);
    store(doc, s, stepName);
    step.finish(true);
    changedSince(doc, before, r);
    return true;
}

// ---- constraints: what a face is now ------------------------------------------------------------------------------------

std::unique_ptr<ON_Brep> brepOf(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) return std::make_unique<ON_Brep>(*b);
    if (const auto* x = ON_Extrusion::Cast(&g)) return std::unique_ptr<ON_Brep>(x->BrepForm());
    return nullptr;
}

PartRef partRef(const std::string& name)
{
    if (!name.empty() && std::all_of(name.begin(), name.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
        return PartRef(std::stoi(name));
    return PartRef(name);
}

// The face of `o` named so, as a brep face index (why when it is gone).
int faceIndex(const Document& doc, const Object& o, const std::string& name, std::unique_ptr<ON_Brep>& b, std::string& why)
{
    b = brepOf(*o.geometry);
    if (!b) return why = "object " + std::to_string(o.id) + " is no longer a polysurface", -1;
    std::string w;
    const std::vector<int> idx = resolveParts(doc, o, true, {partRef(name)}, w);
    if (!w.empty() || idx.size() != 1) return why = "face '" + name + "' of object " + std::to_string(o.id) + ": " + (w.empty() ? std::string("not found") : w), -1;
    if (idx[0] < 0 || idx[0] >= b->m_F.Count()) return why = "face '" + name + "' of object " + std::to_string(o.id) + " is not there", -1;
    return idx[0];
}

bool facePlane(const Document& doc, const Object& o, const std::string& name, ON_3dPoint& at, ON_3dVector& normal, double tol, std::string& why)
{
    std::unique_ptr<ON_Brep> b;
    const int i = faceIndex(doc, o, name, b, why);
    if (i < 0) return false;
    const ON_BrepFace& f = b->m_F[i];
    ON_Plane pl;
    if (!f.IsPlanar(&pl, std::max(tol, 1e-6))) return why = "face '" + name + "' of object " + std::to_string(o.id) + " is not planar any more", false;
    // The face's outward normal at its middle (its surface's normal, turned for a reversed face).
    const ON_Interval du = f.Domain(0), dv = f.Domain(1);
    ON_3dVector n = f.NormalAt(du.Mid(), dv.Mid());
    if (f.m_bRev) n = -n;
    if (!n.Unitize()) n = pl.zaxis;
    at = pl.origin;
    normal = n;
    return true;
}

bool faceAxis(const Document& doc, const Object& o, const std::string& name, ON_3dPoint& at, ON_3dVector& dir, double tol, std::string& why)
{
    std::unique_ptr<ON_Brep> b;
    const int i = faceIndex(doc, o, name, b, why);
    if (i < 0) return false;
    ON_Cylinder c;
    if (!b->m_F[i].IsCylinder(&c, std::max(tol, 1e-6)))
        return why = "face '" + name + "' of object " + std::to_string(o.id) + " is not cylindrical any more (coaxial needs a cylinder)", false;
    at = c.circle.plane.origin;
    dir = c.circle.plane.zaxis;
    return dir.Unitize();
}

struct Solve {
    bool ok = false;
    std::string why;
    ON_Xform xf = ON_Xform::IdentityTransformation;
    bool frameMoved = false;
};

bool samePlane(const ON_Plane& a, const ON_Plane& b)
{
    return a.origin.DistanceTo(b.origin) <= 1e-12 && (a.xaxis - b.xaxis).Length() <= 1e-12 && (a.yaxis - b.yaxis).Length() <= 1e-12;
}

Solve solveOne(const Document& doc, const Constraint& c)
{
    Solve r;
    const double tol = doc.absoluteTolerance();
    const Object* a = objectOf(doc, c.a);
    const Object* b = objectOf(doc, c.b);
    if (!a || !a->geometry) return r.why = "the object that follows is gone", r;
    if (c.kind != ConstraintKind::Aim && (!b || !b->geometry)) return r.why = "the object it follows is gone", r;
    // B's motion since the last time (by its frame): A goes with it.
    ON_Xform d = ON_Xform::IdentityTransformation;
    if (c.kind != ConstraintKind::Aim && !samePlane(c.bFrame, b->frame)) {
        d.Rotation(c.bFrame, b->frame);
        r.frameMoved = true;
    }
    switch (c.kind) {
    case ConstraintKind::Follow: r.xf = d; break;
    case ConstraintKind::Mate: {
        ON_3dPoint pa, pb;
        ON_3dVector na, nb;
        if (!facePlane(doc, *a, c.faceA, pa, na, tol, r.why) || !facePlane(doc, *b, c.faceB, pb, nb, tol, r.why)) return r;
        pa = d * pa;
        na = d * na;
        na.Unitize();
        // A's face turned to face B's, about its own point, then moved onto B's plane.
        const ON_Xform turn = rotationBetween(na, -nb, pa);
        const double gap = (pa - pb) * nb;
        r.xf = ON_Xform::TranslationTransformation(-gap * nb) * turn * d;
        break;
    }
    case ConstraintKind::Coaxial: {
        ON_3dPoint qa, qb;
        ON_3dVector da, db;
        if (!faceAxis(doc, *a, c.faceA, qa, da, tol, r.why) || !faceAxis(doc, *b, c.faceB, qb, db, tol, r.why)) return r;
        qa = d * qa;
        da = d * da;
        da.Unitize();
        const ON_3dVector want = da * db >= 0 ? db : -db;
        const ON_Xform turn = rotationBetween(da, want, qa);
        ON_3dVector off = qa - qb;
        off = off - (off * db) * db;
        r.xf = ON_Xform::TranslationTransformation(-off) * turn * d;
        break;
    }
    case ConstraintKind::Aim: {
        ON_3dPoint target = c.point;
        if (b && b->geometry) target = objectBox(doc, *b).Center();
        if (!target.IsValid()) return r.why = "the point it aims at is gone", r;
        const ON_3dPoint o = a->frame.origin;
        const ON_3dVector dir = target - o;
        if (dir.Length() <= tol) return r.why = "the point it aims at is at its own origin", r;
        const ON_3dVector axis = c.axis == 0 ? a->frame.xaxis : c.axis == 1 ? a->frame.yaxis : a->frame.zaxis;
        r.xf = rotationBetween(axis, dir, o);
        break;
    }
    }
    r.ok = true;
    return r;
}

std::map<const Document*, std::map<std::string, std::string>>& statusMap()
{
    static std::map<const Document*, std::map<std::string, std::string>> m;
    return m;
}

std::string constraintWords(const Document& doc, const Constraint& c)
{
    std::string s = c.id + " (" + constraintKindName(c.kind) + ": " + objectWords(doc, c.a);
    switch (c.kind) {
    case ConstraintKind::Mate: s += " face '" + c.faceA + "' on " + objectWords(doc, c.b) + " face '" + c.faceB + "'"; break;
    case ConstraintKind::Coaxial: s += " face '" + c.faceA + "' on the axis of " + objectWords(doc, c.b) + " face '" + c.faceB + "'"; break;
    case ConstraintKind::Aim:
        s += std::string(" ") + "xyz"[std::clamp(c.axis, 0, 2)] + " axis toward " + (ON_UuidIsNil(c.b) ? "a point" : objectWords(doc, c.b));
        break;
    case ConstraintKind::Follow: s += " with " + objectWords(doc, c.b); break;
    }
    return s + ")";
}

// Constraints in the order they are enforced: one whose B another follows comes first.
std::vector<size_t> constraintOrder(const Set& s)
{
    std::vector<size_t> out;
    std::vector<int> state(s.constraints.size(), 0);
    std::function<void(size_t)> visit = [&](size_t i) {
        if (state[i]) return;
        state[i] = 1;
        for (size_t j = 0; j < s.constraints.size(); ++j)
            if (j != i && !ON_UuidIsNil(s.constraints[i].b) && s.constraints[j].a == s.constraints[i].b) visit(j);
        state[i] = 2;
        out.push_back(i);
    };
    for (size_t i = 0; i < s.constraints.size(); ++i) visit(i);
    return out;
}

const bool kEnforceHook = addStepEndHook([](Document& doc) { enforce(doc); }, StepPass::LiveParams);

// Card 77J (62C): after an undo or a redo the sliders driven by parameters take the parameters' values again at once (the
// node graph is not in the model's undo); only the sliders, nothing in the model changes.
const bool kSliderUndoHook = addUndoRedoHook([](Document& doc) { syncSliders(doc); });

}  // namespace

// ---- the set ------------------------------------------------------------------------------------------------------------

const Param* Set::find(const std::string& name) const
{
    for (const Param& p : params)
        if (p.name == name) return &p;
    return nullptr;
}
Param* Set::find(const std::string& name)
{
    for (Param& p : params)
        if (p.name == name) return &p;
    return nullptr;
}

const char* targetKindName(TargetKind k)
{
    switch (k) {
    case TargetKind::Modifier: return "modifier";
    case TargetKind::History: return "history";
    case TargetKind::Slider: return "slider";
    case TargetKind::Transform: return "transform";
    }
    return "?";
}

const char* constraintKindName(ConstraintKind k)
{
    switch (k) {
    case ConstraintKind::Mate: return "mate";
    case ConstraintKind::Coaxial: return "coaxial";
    case ConstraintKind::Aim: return "aim";
    case ConstraintKind::Follow: return "follow";
    }
    return "?";
}

std::optional<ConstraintKind> constraintKindNamed(const std::string& name)
{
    const std::string t = lower(name);
    if (t == "mate" || t == "contact" || t == "contacts" || t == "on") return ConstraintKind::Mate;
    if (t == "coaxial") return ConstraintKind::Coaxial;
    if (t == "aim" || t == "toward") return ConstraintKind::Aim;
    if (t == "follow" || t == "parent" || t == "with") return ConstraintKind::Follow;
    return std::nullopt;
}

Set read(const Document& doc)
{
    Set s;
    bool found = false;
    const std::string text = documentTextValue(doc, kTextKey, &found);
    if (!found || text.empty()) return s;
    const auto v = json::parse(text);
    if (!v || !v->isObject()) return s;
    if (const json::Value* ps = v->get("params"); ps && ps->isArray())
        for (const json::Value& x : ps->items) {
            Param p;
            p.name = x.str("name");
            p.value = x.num("value");
            p.expr = x.str("expr");
            p.from = x.str("from");
            p.note = x.str("note");
            if (const json::Value* c = x.get("curve"); c && c->isArray())
                for (const json::Value& q : c->items)
                    if (q.isArray() && q.items.size() >= 2) p.curve.emplace_back(q.items[0].n, q.items[1].n);
            if (!p.name.empty()) s.params.push_back(std::move(p));
        }
    if (const json::Value* ls = v->get("links"); ls && ls->isArray())
        for (const json::Value& x : ls->items) {
            Link l;
            l.id = x.str("id");
            l.expr = x.str("expr");
            l.target.kind = targetKindOf(x.str("kind"));
            l.target.object = uuidOf(x.str("object"));
            l.target.key = x.str("key");
            l.target.axis = int(x.num("axis", 2));
            l.target.pivot = point3Of(x.get("pivot"), ON_3dPoint::Origin);
            l.target.last = x.num("last");
            s.links.push_back(std::move(l));
        }
    if (const json::Value* cs = v->get("constraints"); cs && cs->isArray())
        for (const json::Value& x : cs->items) {
            Constraint c;
            c.id = x.str("id");
            c.kind = constraintKindNamed(x.str("kind")).value_or(ConstraintKind::Follow);
            c.a = uuidOf(x.str("a"));
            c.b = uuidOf(x.str("b"));
            c.faceA = x.str("face_a");
            c.faceB = x.str("face_b");
            c.point = point3Of(x.get("point"), ON_3dPoint::UnsetPoint);
            c.axis = int(x.num("axis", 0));
            c.bFrame = planeOf(x.get("b_frame"));
            s.constraints.push_back(std::move(c));
        }
    s.nextLink = int(v->num("next_link", double(s.links.size() + 1)));
    s.nextConstraint = int(v->num("next_constraint", double(s.constraints.size() + 1)));
    return s;
}

std::string write(const Set& s)
{
    json::Value root = json::Value::object();
    root.set("version", json::Value::number(1));
    json::Value ps = json::Value::array();
    for (const Param& p : s.params) {
        json::Value x = json::Value::object();
        x.set("name", json::Value::string(p.name));
        x.set("value", json::Value::number(p.value));
        if (!p.expr.empty()) x.set("expr", json::Value::string(p.expr));
        if (!p.from.empty()) {
            x.set("from", json::Value::string(p.from));
            json::Value c = json::Value::array();
            for (const ON_2dPoint& q : p.curve) {
                json::Value pt = json::Value::array();
                pt.push(json::Value::number(q.x));
                pt.push(json::Value::number(q.y));
                c.push(std::move(pt));
            }
            x.set("curve", std::move(c));
        }
        if (!p.note.empty()) x.set("note", json::Value::string(p.note));
        ps.push(std::move(x));
    }
    root.set("params", std::move(ps));
    json::Value ls = json::Value::array();
    for (const Link& l : s.links) {
        json::Value x = json::Value::object();
        x.set("id", json::Value::string(l.id));
        x.set("kind", json::Value::string(targetKindName(l.target.kind)));
        if (!ON_UuidIsNil(l.target.object)) x.set("object", json::Value::string(uuidText(l.target.object)));
        x.set("key", json::Value::string(l.target.key));
        if (l.target.kind == TargetKind::Transform) {
            x.set("axis", json::Value::number(l.target.axis));
            x.set("pivot", point3(l.target.pivot));
            x.set("last", json::Value::number(l.target.last));
        }
        x.set("expr", json::Value::string(l.expr));
        ls.push(std::move(x));
    }
    root.set("links", std::move(ls));
    json::Value cs = json::Value::array();
    for (const Constraint& c : s.constraints) {
        json::Value x = json::Value::object();
        x.set("id", json::Value::string(c.id));
        x.set("kind", json::Value::string(constraintKindName(c.kind)));
        x.set("a", json::Value::string(uuidText(c.a)));
        if (!ON_UuidIsNil(c.b)) x.set("b", json::Value::string(uuidText(c.b)));
        if (!c.faceA.empty()) x.set("face_a", json::Value::string(c.faceA));
        if (!c.faceB.empty()) x.set("face_b", json::Value::string(c.faceB));
        if (c.point.IsValid()) x.set("point", point3(c.point));
        if (c.kind == ConstraintKind::Aim) x.set("axis", json::Value::number(c.axis));
        x.set("b_frame", planeJson(c.bFrame));
        cs.push(std::move(x));
    }
    root.set("constraints", std::move(cs));
    root.set("next_link", json::Value::number(s.nextLink));
    root.set("next_constraint", json::Value::number(s.nextConstraint));
    return json::write(root);
}

void store(Document& doc, const Set& s, const std::string& step)
{
    doc.changeDocumentText(kTextKey, s.empty() ? std::string() : write(s), step);
}

// ---- values ---------------------------------------------------------------------------------------------------------------

double curveValue(const std::vector<ON_2dPoint>& curve, double x)
{
    if (curve.empty()) return 0;
    if (x <= curve.front().x) return curve.front().y;
    if (x >= curve.back().x) return curve.back().y;
    for (size_t i = 1; i < curve.size(); ++i)
        if (x <= curve[i].x) {
            const ON_2dPoint& p = curve[i - 1];
            const ON_2dPoint& q = curve[i];
            if (q.x - p.x <= 0) return q.y;
            if (x == q.x) return q.y;
            const double t = (x - p.x) / (q.x - p.x);
            return p.y + t * (q.y - p.y);
        }
    return curve.back().y;
}

std::vector<std::string> namesRead(const Set& s, const std::string& expr, std::vector<std::string>* unknown)
{
    std::vector<std::string> out;
    for (const std::string& n : nodes::expressionNames(expr)) {
        if (s.find(n)) out.push_back(n);
        else if (n == "e") continue;  // the constant
        else if (unknown) unknown->push_back(n);
    }
    return out;
}

Evaluated evaluate(const Set& s)
{
    Evaluated e;
    std::map<std::string, std::vector<std::string>> deps;
    for (const Param& p : s.params) {
        std::vector<std::string> d;
        if (!p.expr.empty()) {
            std::vector<std::string> unknown;
            d = namesRead(s, p.expr, &unknown);
            if (!unknown.empty()) {
                std::string names;
                for (const Param& q : s.params) names += (names.empty() ? "" : ", ") + q.name;
                e.error = p.name + " = " + p.expr + " reads '" + unknown.front() + "', which is no parameter (there are: " + names + ")";
                return e;
            }
        }
        if (!p.from.empty()) {
            if (!s.find(p.from)) {
                e.error = p.name + " is driven by '" + p.from + "', which is no parameter";
                return e;
            }
            d.push_back(p.from);
        }
        deps[p.name] = d;
    }
    std::map<std::string, int> colour;
    std::vector<std::string> path;
    std::function<bool(const std::string&)> visit = [&](const std::string& n) {
        colour[n] = 1;
        path.push_back(n);
        for (const std::string& d : deps[n]) {
            if (colour[d] == 1) {
                const auto at = std::find(path.begin(), path.end(), d);
                e.cycle.assign(at, path.end());
                return false;
            }
            if (colour[d] == 0 && !visit(d)) return false;
        }
        colour[n] = 2;
        path.pop_back();
        e.order.push_back(n);
        return true;
    };
    for (const Param& p : s.params)
        if (colour[p.name] == 0 && !visit(p.name)) {
            std::string ring, names;
            for (const std::string& n : e.cycle) ring += n + " -> ", names += (names.empty() ? "" : ", ") + n;
            ring += e.cycle.front();
            e.error = "refused: the parameters read each other in a cycle (" + ring + "); the parameters in it: " + names;
            e.order.clear();
            return e;
        }
    for (const std::string& n : e.order) {
        const Param* p = s.find(n);
        double v = p->value;
        if (!p->expr.empty()) {
            std::string w;
            const auto x = nodes::evaluateExpression(p->expr, e.values, &w);
            if (!x) {
                e.error = n + " = " + p->expr + ": " + w;
                return e;
            }
            v = *x;
        } else if (!p->from.empty()) {
            v = curveValue(p->curve, e.values.at(p->from));
        }
        if (!std::isfinite(v)) {
            e.error = n + " is not a finite number (" + (p->expr.empty() ? std::string("its driver") : p->expr) + ")";
            return e;
        }
        e.values[n] = v;
    }
    e.ok = true;
    return e;
}

// ---- changes --------------------------------------------------------------------------------------------------------------

bool define(Document& doc, const Param& p, std::string* why, Report* r)
{
    if (p.name.empty()) return fail(why, "a parameter needs a name");
    for (char c : p.name)
        if (c == '.' || c == ' ' || c == '(' || c == ')' || c == '+' || c == '-' || c == '*' || c == '/' || c == '^' || c == ',' || c == '=')
            return fail(why, "'" + p.name + "' is no name an expression can read (letters, digits and _; Chinese is fine)");
    if (std::isdigit(static_cast<unsigned char>(p.name[0]))) return fail(why, "a parameter's name cannot start with a digit");
    if (p.name == "pi" || p.name == "euler" || p.name == "and" || p.name == "or" || p.name == "not") return fail(why, "'" + p.name + "' is a word of the expressions");
    if (!p.from.empty() && p.curve.size() < 2) return fail(why, "a driver needs at least two points [[x, y], ...]");
    Set s = read(doc);
    Param n = p;
    std::sort(n.curve.begin(), n.curve.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x; });
    if (Param* old = s.find(p.name)) {
        if (n.note.empty()) n.note = old->note;
        *old = n;
    } else {
        s.params.push_back(n);
    }
    std::string step = "Define parameter " + p.name;
    if (r) r->notes.push_back(p.name + (p.expr.empty() ? p.from.empty() ? " = " + num(p.value) : " driven by " + p.from : " = " + p.expr));
    return commit(doc, std::move(s), step, why, r);
}

bool setValues(Document& doc, const std::vector<std::pair<std::string, double>>& values, std::string* why, Report* r)
{
    if (values.empty()) return fail(why, "give a value to set");
    Set s = read(doc);
    std::string step = "Set parameter";
    for (const auto& [name, v] : values) {
        Param* p = s.find(name);
        if (!p) {
            std::string names;
            for (const Param& q : s.params) names += (names.empty() ? "" : ", ") + q.name;
            return fail(why, "no parameter '" + name + "' (" + (names.empty() ? std::string("none defined; params op=define makes one") : "there are: " + names) + ")");
        }
        if (!p->expr.empty()) return fail(why, name + " is worked out (= " + p->expr + "): set the parameters it reads, or define it again with a value");
        if (!p->from.empty()) return fail(why, name + " is driven by " + p->from + ": set " + p->from + ", or define it again with a value");
        if (!std::isfinite(v)) return fail(why, name + ": the value is not a finite number");
        p->value = v;
        step += " " + name + "=" + num(v);
        if (r) r->notes.push_back(name + " = " + num(v));
    }
    return commit(doc, std::move(s), step, why, r);
}

bool drive(Document& doc, const std::string& name, const std::string& from, std::vector<ON_2dPoint> curve, std::string* why, Report* r)
{
    if (from.empty()) return fail(why, "drive needs from= (the parameter driving it)");
    Set s = read(doc);
    if (!s.find(from)) return fail(why, "no parameter '" + from + "' to drive with (params op=define makes one)");
    Param p;
    if (const Param* old = s.find(name)) p = *old;
    p.name = name;
    p.expr.clear();
    p.from = from;
    p.curve = std::move(curve);
    return define(doc, p, why, r);
}

bool removeParam(Document& doc, const std::string& name, std::string* why)
{
    Set s = read(doc);
    if (!s.find(name)) return fail(why, "no parameter '" + name + "'");
    for (const Param& p : s.params) {
        if (p.name == name) continue;
        const auto reads = namesRead(s, p.expr);
        if (std::find(reads.begin(), reads.end(), name) != reads.end() || p.from == name)
            return fail(why, name + " is read by " + p.name + ": change that one first");
    }
    for (const Link& l : s.links) {
        const auto reads = namesRead(s, l.expr);
        if (std::find(reads.begin(), reads.end(), name) != reads.end()) return fail(why, name + " is read by link " + l.id + ": unlink it first");
    }
    s.params.erase(std::remove_if(s.params.begin(), s.params.end(), [&](const Param& p) { return p.name == name; }), s.params.end());
    store(doc, s, "Remove parameter " + name);
    return true;
}

bool link(Document& doc, ObjectId object, Target t, const std::string& expr, std::string* why, Report* r, std::optional<ON_3dPoint> pivotWorld,
          std::optional<double> at)
{
    Set s = read(doc);
    if (expr.empty()) return fail(why, "a link needs expr= (an expression of the parameters, \"层高 * 3\")");
    std::vector<std::string> unknown;
    namesRead(s, expr, &unknown);
    if (!unknown.empty()) return fail(why, "'" + unknown.front() + "' is no parameter (params op=define makes one)");
    if (t.kind != TargetKind::Slider) {
        const Object* o = doc.find(object);
        if (!o) return fail(why, "no object " + std::to_string(object) + " (get_scene lists them)");
        t.object = o->uuid;
        std::string w;
        switch (t.kind) {
        case TargetKind::Modifier:
            if (!stackNumber(*o, t.key, &w)) return fail(why, w + " (modifiers op=list id=" + std::to_string(object) + " lists its layers)");
            break;
        case TargetKind::History: {
            const HistoryRecord* h = historyOf(*o);
            if (!h) return fail(why, "object " + std::to_string(object) + " has no construction history");
            if (!h->values.count(t.key)) {
                std::string keys;
                for (const auto& [k, v] : h->values) keys += (keys.empty() ? "" : ", ") + k;
                return fail(why, "its history (" + h->command + ") has no value '" + t.key + "' (it has: " + (keys.empty() ? "none" : keys) + ")");
            }
            break;
        }
        case TargetKind::Transform: {
            t.key = lower(t.key);
            if (t.key != "x" && t.key != "y" && t.key != "z" && t.key != "rotate" && t.key != "scale")
                return fail(why, "a transform link sets x, y, z, rotate or scale, not '" + t.key + "'");
            ON_3dPoint pv;
            if (pivotWorld) pv = *pivotWorld;
            else if (const ON_InstanceRef* ref = ON_InstanceRef::Cast(o->geometry.get())) pv = ref->m_xform * ON_3dPoint::Origin;
            else pv = objectBox(doc, *o).IsValid() ? objectBox(doc, *o).m_min : o->frame.origin;
            t.pivot = toLocal(o->frame, pv);
            t.axis = std::clamp(t.axis, 0, 2);
            t.last = at ? *at : t.key == "scale" ? 1.0 : 0.0;
            break;
        }
        case TargetKind::Slider: break;
        }
    } else {
        if (!getSlider(doc, t.key)) return fail(why, "the node graph has no slider (or number) named '" + t.key + "'");
    }
    Link l;
    l.target = t;
    l.expr = expr;
    bool replaced = false;
    for (Link& x : s.links)
        if (x.target.kind == t.kind && x.target.object == t.object && lower(x.target.key) == lower(t.key)) {
            l.id = x.id;
            if (t.kind == TargetKind::Transform && !pivotWorld && !at) l.target = x.target;  // keep where it stood
            x = l;
            replaced = true;
        }
    if (!replaced) {
        l.id = "L" + std::to_string(s.nextLink++);
        s.links.push_back(l);
    }
    if (r) r->notes.push_back(l.id + ": " + targetWords(doc, l.target) + " = " + expr);
    return commit(doc, std::move(s), "Link " + targetWords(doc, l.target), why, r);
}

int unlink(Document& doc, const std::string& linkId, ObjectId object, const std::string& key, std::string* why)
{
    Set s = read(doc);
    const Object* o = object ? doc.find(object) : nullptr;
    if (object && !o) return fail(why, "no object " + std::to_string(object)), 0;
    const size_t before = s.links.size();
    s.links.erase(std::remove_if(s.links.begin(), s.links.end(),
                                 [&](const Link& l) {
                                     if (!linkId.empty()) return lower(l.id) == lower(linkId);
                                     if (o && l.target.object != o->uuid) return false;
                                     if (!o && l.target.kind != TargetKind::Slider) return false;
                                     return key.empty() || lower(l.target.key) == lower(key);
                                 }),
                  s.links.end());
    const int n = int(before - s.links.size());
    if (n == 0) return fail(why, "no such link (params op=list lists them)"), 0;
    store(doc, s, "Unlink");
    return n;
}

int syncSliders(Document& doc)
{
    Set s = read(doc);
    bool any = false;
    for (const Link& l : s.links) any = any || l.target.kind == TargetKind::Slider;
    if (!any) return 0;
    const Evaluated e = evaluate(s);
    if (!e.ok) return 0;
    int n = 0;
    for (const Link& l : s.links) {
        if (l.target.kind != TargetKind::Slider) continue;
        std::string w;
        const auto v = nodes::evaluateExpression(l.expr, e.values, &w);
        if (!v) continue;
        const auto now = getSlider(doc, l.target.key);
        if (now && std::abs(*now - *v) <= 1e-12 * std::max(1.0, std::abs(*v))) continue;
        n += putSlider(doc, l.target.key, *v, w) ? 1 : 0;
    }
    return n;
}

int applyAll(Document& doc, Report* r)
{
    Set s = read(doc);
    if (s.links.empty()) return 0;
    const Evaluated e = evaluate(s);
    if (!e.ok) {
        if (r) r->problems.push_back(e.error);
        return 0;
    }
    const auto before = snapshot(doc);
    Step step(doc, "Apply parameters");
    const int n = applyLinks(doc, s, e, r);
    if (n > 0) store(doc, s, "Apply parameters");
    step.finish(true);
    changedSince(doc, before, r);
    return n;
}

std::optional<double> targetValue(const Document& doc, const Target& t, std::string* why)
{
    if (t.kind == TargetKind::Slider) {
        const auto v = getSlider(doc, t.key);
        if (!v) fail(why, "no slider '" + t.key + "'");
        return v;
    }
    const Object* o = objectOf(doc, t.object);
    if (!o) return fail(why, "its object is gone"), std::nullopt;
    switch (t.kind) {
    case TargetKind::Modifier: return stackNumber(*o, t.key, why);
    case TargetKind::History: {
        const HistoryRecord* h = historyOf(*o);
        if (!h || !h->values.count(t.key)) return fail(why, "no history value '" + t.key + "'"), std::nullopt;
        return h->values.at(t.key);
    }
    case TargetKind::Transform: return transformValue(*o, t, why);
    case TargetKind::Slider: break;
    }
    return std::nullopt;
}

std::vector<ObjectId> affects(const Document& doc, const Set& s, const std::string& name)
{
    std::set<std::string> names{name};
    for (bool grew = true; grew;) {
        grew = false;
        for (const Param& p : s.params) {
            if (names.count(p.name)) continue;
            const auto reads = namesRead(s, p.expr);
            bool hit = !p.from.empty() && names.count(p.from);
            for (const std::string& n : reads) hit = hit || names.count(n);
            if (hit) names.insert(p.name), grew = true;
        }
    }
    std::vector<ObjectId> out;
    auto add = [&](ObjectId id) {
        if (id && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    };
    for (const Link& l : s.links) {
        bool hit = false;
        for (const std::string& n : namesRead(s, l.expr)) hit = hit || names.count(n);
        if (!hit) continue;
        if (const Object* o = objectOf(doc, l.target.object)) add(o->id);
    }
    for (size_t done = 0; done != out.size();) {
        done = out.size();
        for (ObjectId c : childrenOf(doc, out)) add(c);
        for (const Constraint& c : s.constraints) {
            const Object* b = objectOf(doc, c.b);
            const Object* a = objectOf(doc, c.a);
            if (a && b && std::find(out.begin(), out.end(), b->id) != out.end()) add(a->id);
        }
    }
    return out;
}

void setSliderHooks(SliderGet get, SliderSet set)
{
    sliderGet() = std::move(get);
    sliderSet() = std::move(set);
}

std::optional<double> sliderValueInGraph(const std::string& graphJson, const std::string& name)
{
    if (graphJson.empty()) return std::nullopt;
    nodes::Graph g;
    if (!nodes::readGraph(graphJson, g)) return std::nullopt;
    const nodes::NodeId id = nodes::findNamedNode(g, name);
    const nodes::Node* n = id ? g.node(id) : nullptr;
    const nodes::NodeKind* k = id ? g.kindOf(id) : nullptr;
    if (!n || !k || k->inputs.empty() || (n->kind != "slider" && n->kind != "number" && n->kind != "integer")) return std::nullopt;
    const nodes::Port* p = &k->inputs[0];
    for (const nodes::Port& q : k->inputs)
        if (n->kind == "slider" && q.name == "Value") p = &q;
    const auto it = n->values.find(p->name);
    return numberOf(it != n->values.end() ? it->second : p->defaults);
}

bool setSliderInDocument(Document& doc, const std::string& name, double value, std::string& why)
{
    nodes::Graph g;
    if (doc.nodeGraph().empty() || !nodes::readGraph(doc.nodeGraph(), g, &why)) return why = why.empty() ? "the document has no node graph" : why, false;
    json::Value values = json::Value::object();
    values.set(name, json::Value::number(value));
    const nodes::BuildResult b = nodes::setParams(g, values);
    if (!b.ok) return why = b.error, false;
    doc.setNodeGraph(nodes::writeGraph(g));
    return true;
}

// ---- constraints ------------------------------------------------------------------------------------------------------------

bool keep(Document& doc, Constraint c, std::string* why, std::string* id)
{
    const Object* a = objectOf(doc, c.a);
    const Object* b = objectOf(doc, c.b);
    if (!a) return fail(why, "the object that follows (A) is not in the model");
    if (c.kind != ConstraintKind::Aim && !b) return fail(why, "the object it follows (B) is not in the model");
    if (c.kind == ConstraintKind::Aim && !b && !c.point.IsValid()) return fail(why, "aim needs a point or an object to aim at");
    if (b && a == b) return fail(why, "an object cannot follow itself");
    if ((c.kind == ConstraintKind::Mate || c.kind == ConstraintKind::Coaxial) && (c.faceA.empty() || c.faceB.empty()))
        return fail(why, std::string(constraintKindName(c.kind)) + " needs face_a and face_b (names from list_faces: \"bottom\", \"top\")");
    Set s = read(doc);
    // A loop of objects following each other is refused.
    if (b) {
        std::vector<std::string> chain{std::to_string(a->id), std::to_string(b->id)};
        ON_UUID at = c.b;
        for (int guard = 0; guard < 1000; ++guard) {
            const Constraint* next = nullptr;
            for (const Constraint& x : s.constraints)
                if (x.a == at && !ON_UuidIsNil(x.b)) next = &x;
            if (!next) break;
            const Object* nb = objectOf(doc, next->b);
            chain.push_back(nb ? std::to_string(nb->id) : "?");
            if (next->b == c.a) {
                std::string ring;
                for (size_t i = 0; i < chain.size(); ++i) ring += (i ? " -> " : "") + std::string("object ") + chain[i];
                return fail(why, "refused: the objects would follow each other in a loop (" + ring + ")");
            }
            at = next->b;
        }
    }
    if (b) c.bFrame = b->frame;
    // It must be possible now.
    const Solve probe = solveOne(doc, c);
    if (!probe.ok) return fail(why, "refused: " + probe.why);
    // The same kind between the same objects (and faces) is kept once.
    for (const Constraint& x : s.constraints)
        if (x.kind == c.kind && x.a == c.a && x.b == c.b && lower(x.faceA) == lower(c.faceA) && lower(x.faceB) == lower(c.faceB))
            return fail(why, "already kept as " + x.id);
    c.id = "C" + std::to_string(s.nextConstraint++);
    if (id) *id = c.id;
    s.constraints.push_back(c);
    Step step(doc, "Keep " + std::string(constraintKindName(c.kind)));
    store(doc, s, "Keep");
    step.finish(true);  // enforced at the end of the step (it holds now, or is made to)
    return true;
}

bool keepRelation(Document& doc, ObjectId aId, ObjectId bId, const std::string& relation, int index, std::string* why, std::string* id)
{
    const Object* a = doc.find(aId);
    const Object* b = doc.find(bId);
    if (!a || !b) return fail(why, "keep needs two objects of the model (ids=[A, B]: A follows B)");
    const std::string rel = lower(relation);
    Constraint c;
    c.a = a->uuid;
    c.b = b->uuid;
    if (rel == "follow") {
        c.kind = ConstraintKind::Follow;
        return keep(doc, c, why, id);
    }
    const Info found = relations(doc, {aId, bId}, 10 * doc.absoluteTolerance());
    if (const Info* err = found.get("error")) return fail(why, err->text);
    const Info* pairs = found.get("pairs");
    const Info* pair = pairs && !pairs->list.empty() ? &pairs->list.front() : nullptr;
    const Info* contacts = pair ? pair->get("contacts") : nullptr;
    const Info* coaxial = pair ? pair->get("coaxial") : nullptr;
    auto faceName = [&](const Object& o, int face) {
        const auto names = partNamesOf(o, doc.absoluteTolerance());
        return names && face >= 0 && face < int(names->faces.size()) ? names->faces[size_t(face)].alias : std::to_string(face);
    };
    std::vector<const Info*> planar;
    if (contacts)
        for (const Info& x : contacts->list)
            if (const Info* t = x.get("type"); t && t->text == "plane") planar.push_back(&x);
    auto pick = [&](const std::vector<const Info*>& list) -> const Info* { return index >= 0 && index < int(list.size()) ? list[size_t(index)] : nullptr; };
    std::vector<const Info*> axes;
    if (coaxial)
        for (const Info& x : coaxial->list)
            if (x.get("type_a") && x.get("type_a")->text == "cylinder" && x.get("type_b") && x.get("type_b")->text == "cylinder") axes.push_back(&x);
    const Info* chosen = nullptr;
    if (rel == "contact" || rel == "mate" || (rel.empty() && !planar.empty())) {
        chosen = pick(planar);
        if (!chosen)
            return fail(why, "relations reads no planar contact" + std::string(planar.empty() ? "" : " number " + std::to_string(index)) + " between object " +
                                 std::to_string(aId) + " and object " + std::to_string(bId) + " (relations ids=[" + std::to_string(aId) + ", " +
                                 std::to_string(bId) + "] shows what it reads; give face_a and face_b, or relation=follow)");
        c.kind = ConstraintKind::Mate;
    } else if (rel == "coaxial" || (rel.empty() && !axes.empty())) {
        chosen = pick(axes);
        if (!chosen) return fail(why, "relations reads no coaxial cylinders between object " + std::to_string(aId) + " and object " + std::to_string(bId));
        c.kind = ConstraintKind::Coaxial;
    } else if (rel.empty()) {
        c.kind = ConstraintKind::Follow;
        return keep(doc, c, why, id);
    } else {
        return fail(why, "keep takes relation=contact, coaxial, follow or aim (aim: with point= or the object to aim at)");
    }
    c.faceA = faceName(*a, int(chosen->get("face_a")->number));
    c.faceB = faceName(*b, int(chosen->get("face_b")->number));
    return keep(doc, c, why, id);
}

int release(Document& doc, const std::string& id, ObjectId aId, std::string* why)
{
    Set s = read(doc);
    const Object* a = aId ? doc.find(aId) : nullptr;
    const size_t before = s.constraints.size();
    s.constraints.erase(std::remove_if(s.constraints.begin(), s.constraints.end(),
                                       [&](const Constraint& c) {
                                           if (!id.empty()) return lower(c.id) == lower(id);
                                           return a && (c.a == a->uuid || c.b == a->uuid);
                                       }),
                        s.constraints.end());
    const int n = int(before - s.constraints.size());
    if (n == 0) return fail(why, "no such constraint (relations op=list_kept lists them)"), 0;
    store(doc, s, "Release");
    return n;
}

std::vector<ObjectId> enforce(Document& doc)
{
    std::vector<ObjectId> moved;
    bool found = false;
    const std::string text = documentTextValue(doc, kTextKey, &found);
    if (!found || text.find("\"constraints\":[{") == std::string::npos) return moved;
    Set s = read(doc);
    auto& status = statusMap()[&doc];
    bool dirty = false;
    for (size_t i : constraintOrder(s)) {
        Constraint& c = s.constraints[i];
        const Solve r = solveOne(doc, c);
        const std::string was = status.count(c.id) ? status[c.id] : std::string();
        status[c.id] = r.ok ? std::string() : r.why;
        if (!r.ok) {
            if (was != r.why) stepMessage(tr("Constraint %1 stopped: %2; the object stays where it is.", constraintWords(doc, c), r.why));
            continue;
        }
        if (!was.empty()) stepMessage(tr("Constraint %1 holds again.", c.id));
        const Object* a = objectOf(doc, c.a);
        if (!nearIdentity(r.xf) && a && transformObject(doc, a->id, r.xf)) moved.push_back(a->id);
        if (r.frameMoved) {
            c.bFrame = objectOf(doc, c.b)->frame;
            dirty = true;
        }
    }
    if (dirty) store(doc, s, "Constraints");
    return moved;
}

std::string constraintStatus(const Document& doc, const Constraint& c)
{
    const Solve r = solveOne(doc, c);
    return r.ok ? std::string() : r.why;
}

// ---- card 51C ------------------------------------------------------------------------------------------------------------

ObjectId optionCounterpart(const Document& doc, ObjectId id, const std::string& groupOption, std::string* why)
{
    const size_t slash = groupOption.rfind('/');
    if (slash == std::string::npos) return fail(why, "give the option as \"Group/Option\" (design_options lists them)"), 0;
    const std::string group = groupOption.substr(0, slash), option = groupOption.substr(slash + 1);
    const options::Set set = options::read(doc);
    const int g = set.find(group);
    if (g < 0) return fail(why, "no design option group '" + group + "'"), 0;
    if (set.groups[size_t(g)].find(option) < 0) return fail(why, "group '" + group + "' has no option '" + option + "'"), 0;
    const Object* o = doc.find(id);
    if (!o) return fail(why, "no object " + std::to_string(id)), 0;
    const options::Where w = options::whereIs(doc, set, *o);
    if (w.group != g) return fail(why, "object " + std::to_string(id) + " is in no option of '" + group + "'"), 0;
    const std::string own = set.groups[size_t(g)].options[size_t(w.option)].name;
    const std::vector<ObjectId> mine = options::members(doc, group, own), theirs = options::members(doc, group, option);
    const auto at = std::find(mine.begin(), mine.end(), id);
    const size_t i = size_t(at - mine.begin());
    if (at == mine.end() || i >= theirs.size())
        return fail(why, "option '" + option + "' has no object at the place object " + std::to_string(id) + " has in option '" + own + "'"), 0;
    return theirs[i];
}

std::vector<ObjectId> blendOptions(Document& doc, const std::string& group, const std::string& from, const std::string& to, double weight,
                                   std::string* why)
{
    const std::vector<ObjectId> a = options::members(doc, group, from), b = options::members(doc, group, to);
    if (a.empty()) return fail(why, "option '" + from + "' of '" + group + "' has no objects"), std::vector<ObjectId>{};
    if (a.size() != b.size())
        return fail(why, "options '" + from + "' and '" + to + "' have " + std::to_string(a.size()) + " and " + std::to_string(b.size()) +
                             " objects: MorphBlend pairs them one to one"),
               std::vector<ObjectId>{};
    Step step(doc, "Blend options " + from + " and " + to);
    const std::string tag = group + "/" + to;
    for (size_t i = 0; i < a.size(); ++i) {
        const Object* o = doc.find(a[i]);
        auto s = stackOf(doc, *o);
        int layer = -1;
        for (size_t k = 0; k < s->layers.size(); ++k)
            if (s->layers[k].kind == ModKind::MorphBlend && s->layers[k].param("Option") && s->layers[k].param("Option")->text == tag) layer = int(k);
        std::string w;
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.17g", weight);
        if (layer < 0) {
            evaluateStack(*s, doc.absoluteTolerance(), true);
            const auto& input = s->layers.empty() ? s->base : s->cache.back().geometry;
            Modifier m = defaultModifier(ModKind::MorphBlend, input ? *input : *o->geometry, ON_Plane::World_xy);
            m.id = "m" + std::to_string(s->nextId++);
            if (!setParam(m, "Target", "#" + std::to_string(b[i]), &doc, w) || !setParam(m, "Weight", buf, &doc, w) || !setParam(m, "Option", tag, &doc, w))
                return fail(why, w), std::vector<ObjectId>{};
            s->layers.push_back(m);
            s->cache.resize(s->layers.size());
            s->cache.back() = {};
        } else {
            s = editedCopy(*s, size_t(layer));
            if (!setParam(s->layers[size_t(layer)], "Weight", buf, &doc, w)) return fail(why, w), std::vector<ObjectId>{};
        }
        std::vector<std::string> problems;
        if (!applyStack(doc, a[i], s, &w, &problems)) return fail(why, w), std::vector<ObjectId>{};
        if (!problems.empty()) return fail(why, "object " + std::to_string(a[i]) + ": " + problems.front()), std::vector<ObjectId>{};
    }
    step.finish(true);
    return a;
}

// ---- answers ------------------------------------------------------------------------------------------------------------

std::string targetWords(const Document& doc, const Target& t)
{
    switch (t.kind) {
    case TargetKind::Slider: return "slider '" + t.key + "'";
    case TargetKind::Modifier: return objectWords(doc, t.object) + " modifier " + t.key;
    case TargetKind::History: return objectWords(doc, t.object) + " history value '" + t.key + "'";
    case TargetKind::Transform: {
        std::string s = objectWords(doc, t.object) + " " + t.key;
        if (t.key == "rotate") s += std::string(" (about its frame's ") + "xyz"[std::clamp(t.axis, 0, 2)] + " axis)";
        return s;
    }
    }
    return {};
}

Info paramsInfo(const Document& doc)
{
    const Set s = read(doc);
    const Evaluated e = evaluate(s);
    Info r = Info::mapOf();
    std::vector<Info> ps;
    for (const Param& p : s.params) {
        Info x = Info::mapOf();
        x.set("name", Info::of(p.name));
        x.set("value", Info::of(e.ok && e.values.count(p.name) ? e.values.at(p.name) : p.value));
        if (!p.expr.empty()) x.set("expr", Info::of(p.expr));
        if (!p.from.empty()) {
            Info d = Info::mapOf();
            d.set("from", Info::of(p.from));
            std::vector<Info> pts;
            for (const ON_2dPoint& q : p.curve) pts.push_back(Info::listOf({Info::of(q.x), Info::of(q.y)}));
            d.set("points", Info::listOf(std::move(pts)));
            x.set("driven", std::move(d));
        }
        if (!p.note.empty()) x.set("note", Info::of(p.note));
        std::vector<Info> objs;
        for (ObjectId id : affects(doc, s, p.name)) objs.push_back(Info::of(int(id)));
        x.set("affects", Info::listOf(std::move(objs)));
        std::vector<Info> ls;
        std::set<std::string> reach{p.name};
        for (const Link& l : s.links)
            for (const std::string& n : namesRead(s, l.expr))
                if (n == p.name) ls.push_back(Info::of(l.id));
        if (!ls.empty()) x.set("links", Info::listOf(std::move(ls)));
        ps.push_back(std::move(x));
    }
    r.set("params", Info::listOf(std::move(ps)));
    std::vector<Info> ls;
    for (const Link& l : s.links) {
        Info x = Info::mapOf();
        x.set("id", Info::of(l.id));
        x.set("kind", Info::of(targetKindName(l.target.kind)));
        if (const Object* o = objectOf(doc, l.target.object)) x.set("object", Info::of(int(o->id)));
        x.set("key", Info::of(l.target.key));
        x.set("target", Info::of(targetWords(doc, l.target)));
        x.set("expr", Info::of(l.expr));
        if (e.ok)
            if (const auto v = nodes::evaluateExpression(l.expr, e.values)) x.set("value", Info::of(*v));
        std::string w;
        if (const auto now = targetValue(doc, l.target, &w)) x.set("now", Info::of(*now));
        else x.set("problem", Info::of(w));
        ls.push_back(std::move(x));
    }
    r.set("links", Info::listOf(std::move(ls)));
    if (!e.ok) r.set("error", Info::of(e.error));
    r.set("how", Info::of("params op=set name= value= (or values={...}) changes plain parameters; everything reading them is worked out again "
                          "(parameters in order, then links, then construction history and kept constraints) as one undo step. op=define name= "
                          "value= | expr= makes or changes one; op=drive name= from= points=[[x,y],...]; op=link id= expr= with modifier= "
                          "(\"m2.Degrees\"), history= (a value's key), slider= (a node graph slider's name) or transform= (x, y, z, rotate, "
                          "scale); op=unlink link=."));
    return r;
}

Info constraintsInfo(const Document& doc)
{
    const Set s = read(doc);
    std::vector<Info> cs;
    for (const Constraint& c : s.constraints) {
        Info x = Info::mapOf();
        x.set("id", Info::of(c.id));
        x.set("kind", Info::of(constraintKindName(c.kind)));
        if (const Object* a = objectOf(doc, c.a)) x.set("a", Info::of(int(a->id)));
        if (const Object* b = objectOf(doc, c.b)) x.set("b", Info::of(int(b->id)));
        if (!c.faceA.empty()) x.set("face_a", Info::of(c.faceA));
        if (!c.faceB.empty()) x.set("face_b", Info::of(c.faceB));
        if (c.point.IsValid()) x.set("point", Info::of(c.point));
        if (c.kind == ConstraintKind::Aim) x.set("axis", Info::of(std::string(1, "xyz"[std::clamp(c.axis, 0, 2)])));
        const std::string why = constraintStatus(doc, c);
        x.set("holds", Info::of(why.empty()));
        if (!why.empty()) x.set("stopped", Info::of(why + "; the object stays where it is"));
        x.set("words", Info::of(constraintWords(doc, c)));
        cs.push_back(std::move(x));
    }
    Info r = Info::mapOf();
    r.set("constraints", Info::listOf(std::move(cs)));
    return r;
}

}  // namespace dn::live
