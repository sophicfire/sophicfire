// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47D: tracery patterns in a document: field, cut, map (core/TraceryPattern.h). Our own code; the mapping bends
// geometry with the deform machinery FlowAlongSrf uses (core/Deform.h).
#include "core/TraceryPattern.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <set>

#include "core/Deform.h"
#include "core/GeometryEval.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/SurfaceTools.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/nodes/Json.h"

namespace dn::tracery {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTau = 2 * kPi;

std::string num(double v)
{
    if (std::fabs(v) < 5e-13) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.12g", v);
    return buf;
}

std::string shortNum(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.4g", v);
    return buf;
}

std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

void setStrings(Document& doc, ObjectId id, const std::vector<std::pair<std::string, std::string>>& add)
{
    const Object* o = doc.find(id);
    if (!o) return;
    auto s = o->userStrings;
    for (const auto& [k, v] : add) {
        bool found = false;
        for (auto& [k2, v2] : s)
            if (k2 == k) v2 = v, found = true;
        if (!found) s.emplace_back(k, v);
    }
    if (s != o->userStrings) doc.setObjectUserStrings(id, s);
}

double rootValue(const Graph& g, const std::string& name, double fallback)
{
    const Item* it = g.item(name);
    if (!it || it->op != "number" || it->args.empty()) return fallback;
    try {
        return std::stod(it->args[0]);
    } catch (...) {
        return fallback;
    }
}

Graph planeGraph(const ON_Plane& p)
{
    Graph g;
    g.name = "Pattern";
    g.plane = p;
    return g;
}

Vec2 polar2(Vec2 c, double r, double a) { return {c.x + r * std::cos(a), c.y + r * std::sin(a)}; }

Vec2 midOf(const ProductCurve& c)
{
    if (!c.isArc) return {(c.p0.x + c.p1.x) / 2, (c.p0.y + c.p1.y) / 2};
    return polar2(c.c, c.r, c.a0 + c.sweep / 2);
}

std::unique_ptr<ON_Curve> exactCurve(const ON_Plane& pl, const ProductCurve& c)
{
    const Graph g = planeGraph(pl);
    return std::make_unique<ON_NurbsCurve>(toNurbs(g, c));
}

// A plane curve (in local x, y) bent by a map, within `tol`.
std::unique_ptr<ON_Curve> bent(const ProductCurve& c, const Morph& m, double tol)
{
    const Graph g = planeGraph(ON_xy_plane);
    const ON_NurbsCurve n = toNurbs(g, c);
    Deformed d = deform(n, m, tol);
    if (!d.geometry) return nullptr;
    ON_Curve* out = ON_Curve::Cast(d.geometry.get());
    if (!out) return nullptr;
    d.geometry.release();
    return std::unique_ptr<ON_Curve>(out);
}

// A loop bent edge by edge (its corners kept sharp), each edge by its own map.
std::unique_ptr<ON_Curve> bentLoop(const BarLoop& l, const std::function<Morph(const ProductCurve&)>& morphOf, double tol,
                                   const std::function<std::vector<ProductCurve>(const ProductCurve&)>& split = nullptr)
{
    auto pc = std::make_unique<ON_PolyCurve>();
    for (const ProductCurve& e0 : l.edges) {
        const std::vector<ProductCurve> parts = split ? split(e0) : std::vector<ProductCurve>{e0};
        for (const ProductCurve& e : parts) {
            auto c = bent(e, morphOf(e), tol);
            if (!c) continue;
            if (pc->Count() > 0) c->SetStartPoint(pc->PointAtEnd());
            pc->Append(c.release());
        }
    }
    if (pc->Count() == 0) return nullptr;
    if (ON_Curve* last = pc->SegmentCurve(pc->Count() - 1)) last->SetEndPoint(pc->PointAtStart());
    return pc;
}

// ---------------------------------------------------------------- the maps

Morph rollMorph(double L, double inner, double y0, const ON_Plane& pl)
{
    return [=](const ON_3dPoint& p) {
        const Vec2 q = rollPoint({p.x, p.y}, L, inner, y0);
        return pl.PointAt(q.x, q.y) + p.z * pl.zaxis;
    };
}

Morph unrollMorph(double L, double inner, double from, const ON_Plane& pl)
{
    return [=](const ON_3dPoint& p) {
        const Vec2 q = unrollPoint({p.x, p.y}, L, inner, 0, from);
        return pl.PointAt(q.x, q.y) + p.z * pl.zaxis;
    };
}

// A rolled curve: lines along the strip become exact arcs, lines across it exact radial lines; anything else bent.
std::unique_ptr<ON_Curve> rollCurve(const ProductCurve& c, double L, double inner, double y0, const ON_Plane& pl, double tol, bool& exact)
{
    const double scale = std::max(1.0, L);
    if (!c.isArc && std::fabs(c.p0.y - c.p1.y) < 1e-12 * scale) {
        ProductCurve a;
        a.isArc = true;
        a.r = inner * std::exp(kTau * (c.p0.y - y0) / L);
        a.a0 = kTau * c.p0.x / L;
        a.sweep = kTau * (c.p1.x - c.p0.x) / L;
        a.full = std::fabs(std::fabs(a.sweep) - kTau) < 1e-12;
        return exactCurve(pl, a);
    }
    if (!c.isArc && std::fabs(c.p0.x - c.p1.x) < 1e-12 * scale) {
        ProductCurve s;
        s.isArc = false;
        s.p0 = rollPoint(c.p0, L, inner, y0);
        s.p1 = rollPoint(c.p1, L, inner, y0);
        return exactCurve(pl, s);
    }
    exact = false;
    return bent(c, rollMorph(L, inner, y0, pl), tol);
}

// A curve in parts each turning at most `maxAngle` round the origin (for unrolling: each part takes its own branch).
std::vector<ProductCurve> partsByAngle(const ProductCurve& c, double maxAngle)
{
    const int samples = 48;
    double turn = 0, prev = 0;
    for (int k = 0; k <= samples; ++k) {
        const Vec2 p = c.isArc ? polar2(c.c, c.r, c.a0 + c.sweep * k / samples)
                               : Vec2{c.p0.x + (c.p1.x - c.p0.x) * k / samples, c.p0.y + (c.p1.y - c.p0.y) * k / samples};
        const double a = std::atan2(p.y, p.x);
        if (k > 0) {
            double d = a - prev;
            while (d > kPi) d -= kTau;
            while (d < -kPi) d += kTau;
            turn += std::fabs(d);
        }
        prev = a;
    }
    const int n = std::clamp(int(std::ceil(turn / maxAngle)), 1, 64);
    std::vector<ProductCurve> out;
    for (int k = 0; k < n; ++k) {
        ProductCurve q = c;
        if (c.isArc) {
            q.full = false;
            q.a0 = c.a0 + c.sweep * k / n;
            q.sweep = c.sweep / n;
        } else {
            q.p0 = {c.p0.x + (c.p1.x - c.p0.x) * k / n, c.p0.y + (c.p1.y - c.p0.y) * k / n};
            q.p1 = {c.p0.x + (c.p1.x - c.p0.x) * (k + 1) / n, c.p0.y + (c.p1.y - c.p0.y) * (k + 1) / n};
        }
        out.push_back(q);
    }
    return out;
}

struct SurfaceMap {
    std::shared_ptr<const ON_Surface> s;
    std::function<void(double x, double y, double& u, double& v)> param;
    ON_3dPoint at(double x, double y, double z) const
    {
        double u = 0, v = 0;
        param(x, y, u, v);
        const ON_Interval U = s->Domain(0), V = s->Domain(1);
        const double uc = std::clamp(u, U.Min(), U.Max()), vc = std::clamp(v, V.Min(), V.Max());
        ON_3dPoint p;
        ON_3dVector su, sv;
        s->Ev1Der(uc, vc, p, su, sv);
        ON_3dVector n = ON_CrossProduct(su, sv);
        n.Unitize();
        return p + (u - uc) * su + (v - vc) * sv + z * n;
    }
    Morph morph() const
    {
        const SurfaceMap self = *this;
        return [self](const ON_3dPoint& p) { return self.at(p.x, p.y, p.z); };
    }
};

std::vector<const ON_Curve*> raw(const std::vector<std::unique_ptr<ON_Curve>>& v)
{
    std::vector<const ON_Curve*> r;
    for (const auto& c : v)
        if (c) r.push_back(c.get());
    return r;
}

// Faces (outer loops and holes) as a flat or extruded Brep on a plane.
std::unique_ptr<ON_Brep> facesBrep(const ON_Plane& pl, const std::vector<RegionFace>& faces, double depth, double tol, std::string& why)
{
    const Graph g = planeGraph(pl);
    std::vector<std::unique_ptr<ON_Curve>> outer, holes;
    for (const RegionFace& f : faces) {
        outer.push_back(loopCurve(g, f.outer));
        for (const BarLoop& h : f.holes) holes.push_back(loopCurve(g, h));
    }
    return barsBrepFromCurves(pl, raw(outer), {raw(holes)}, depth, tol, why);
}

// A Brep's faces joined where they meet (the band's seam).
std::unique_ptr<ON_Brep> joined(std::unique_ptr<ON_Brep> b, double tol)
{
    if (!b || b->m_F.Count() < 2) return b;
    std::vector<std::unique_ptr<ON_Brep>> faces;
    std::vector<const ON_Brep*> rawFaces;
    for (int i = 0; i < b->m_F.Count(); ++i) {
        faces.emplace_back(b->DuplicateFace(i, false));
        if (faces.back()) rawFaces.push_back(faces.back().get());
    }
    JoinBrepsResult j = joinBreps(rawFaces, tol);
    if (j.breps.empty()) return b;
    auto out = std::make_unique<ON_Brep>();
    for (auto& x : j.breps) out->Append(*x);
    return out;
}

std::string groupLabel(const FieldSpec& f)
{
    if (f.symmetry == "rotation") return std::string(f.mirror ? "D" : "C") + std::to_string(f.count) + " rotation";
    if (f.symmetry == "unroll") return std::to_string(f.count) + "-fold rings unrolled";
    if (f.symmetry == "roll") return f.group + " strip of " + std::to_string(f.count) + " rolled into a ring";
    return f.group + " wallpaper";
}

}  // namespace

// ---------------------------------------------------------------- spec

const std::vector<std::string>& mapModeNames()
{
    static const std::vector<std::string> v = {"none", "fit", "ring"};
    return v;
}

json::Value patternJson(const PatternSpec& s)
{
    using json::Value;
    auto pt = [](const ON_3dPoint& p) { return Value::array({Value::number(p.x), Value::number(p.y), Value::number(p.z)}); };
    Value o = Value::object();
    o.set("cell", Value::string(s.cell));
    o.set("bar", Value::number(s.bar));
    o.set("layers", Value::number(s.layers));
    o.set("depth", Value::number(s.depth));
    o.set("skeleton", Value::boolean(s.skeleton));
    Value pl = Value::object();
    pl.set("origin", pt(s.plane.origin));
    pl.set("x", pt(ON_3dPoint(s.plane.xaxis)));
    pl.set("y", pt(ON_3dPoint(s.plane.yaxis)));
    o.set("plane", pl);
    const FieldSpec& f = s.field;
    Value fv = Value::object();
    fv.set("symmetry", Value::string(f.symmetry));
    fv.set("group", Value::string(f.group));
    fv.set("count", Value::number(f.count));
    fv.set("mirror", Value::boolean(f.mirror));
    fv.set("rings", Value::number(f.rings));
    fv.set("centre", Value::boolean(f.centre));
    fv.set("spacing", Value::number(f.spacing));
    fv.set("nx", Value::number(f.nx));
    fv.set("ny", Value::number(f.ny));
    fv.set("dx", Value::number(f.dx));
    fv.set("dy", Value::number(f.dy));
    fv.set("inner", Value::number(f.inner));
    fv.set("outer", Value::number(f.outer));
    fv.set("angle", Value::number(f.angle));
    o.set("field", fv);
    Value cv = Value::object();
    cv.set("mode", Value::string(s.cut.mode));
    cv.set("boundary", Value::number(double(s.boundary)));
    cv.set("frame", Value::number(s.cut.frame));
    cv.set("fadeFrom", Value::string(s.cut.fadeFrom));
    cv.set("fadeDistance", Value::number(s.cut.fadeDistance));
    cv.set("fadePoint", Value::array({Value::number(s.cut.fadePoint.x), Value::number(s.cut.fadePoint.y)}));
    cv.set("fadeMin", Value::number(s.cut.fadeMin));
    o.set("cut", cv);
    Value mv = Value::object();
    mv.set("mode", Value::string(s.map));
    mv.set("surface", Value::number(double(s.surface)));
    mv.set("face", Value::number(s.face));
    mv.set("periods", Value::number(s.periods));
    mv.set("rims", Value::boolean(s.rims));
    mv.set("swap", Value::boolean(s.swap));
    mv.set("flip", Value::boolean(s.flip));
    o.set("map", mv);
    return o;
}

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool word(const json::Value& o, const char* key, const std::vector<std::string>& names, std::string& field, std::string* why)
{
    const json::Value* v = o.get(key);
    if (!v) return true;
    if (!v->isString()) {
        if (why) *why = std::string(key) + " is a word";
        return false;
    }
    const std::string w = lower(v->s);
    for (const std::string& n : names)
        if (n == w) {
            field = n;
            return true;
        }
    if (why) {
        *why = std::string(key) + " is one of";
        for (const std::string& n : names) *why += " " + n;
    }
    return false;
}

void number(const json::Value& o, const char* key, double& field)
{
    if (const json::Value* v = o.get(key); v && v->isNumber()) field = v->n;
}
void integer(const json::Value& o, const char* key, int& field)
{
    if (const json::Value* v = o.get(key); v && v->isNumber()) field = int(std::lround(v->n));
}
void flag(const json::Value& o, const char* key, bool& field)
{
    if (const json::Value* v = o.get(key)) {
        if (v->isBool()) field = v->b;
        else if (v->isNumber()) field = v->n != 0;
        else if (v->isString()) field = lower(v->s) == "yes" || lower(v->s) == "true";
    }
}
std::optional<ON_3dPoint> point3(const json::Value* v)
{
    if (!v || !v->isArray() || v->items.size() < 2) return std::nullopt;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items.size() > 2 ? v->items[2].n : 0);
}

bool fieldFrom(const json::Value& o, FieldSpec& f, std::string* why)
{
    if (!word(o, "symmetry", symmetryNames(), f.symmetry, why)) return false;
    if (const json::Value* g = o.get("group"); g && g->isString()) {
        const std::string w = lower(g->s);
        if (groupOrder(w) == 0) {
            if (why) *why = "group is one of p1 p2 pm pg pmm p4 p4m p3 p6 p6m";
            return false;
        }
        f.group = w;
    }
    integer(o, "count", f.count);
    flag(o, "mirror", f.mirror);
    integer(o, "rings", f.rings);
    flag(o, "centre", f.centre);
    number(o, "spacing", f.spacing);
    integer(o, "nx", f.nx);
    integer(o, "ny", f.ny);
    number(o, "dx", f.dx);
    number(o, "dy", f.dy);
    number(o, "inner", f.inner);
    number(o, "outer", f.outer);
    number(o, "angle", f.angle);
    return true;
}

}  // namespace

std::optional<PatternSpec> patternFromJson(const json::Value& v, const PatternSpec& base, std::string* why)
{
    PatternSpec s = base;
    if (!v.isObject()) {
        if (why) *why = "a pattern spec is an object";
        return std::nullopt;
    }
    if (const json::Value* c = v.get("cell"); c && c->isString()) s.cell = c->s;
    number(v, "bar", s.bar);
    integer(v, "layers", s.layers);
    number(v, "depth", s.depth);
    flag(v, "skeleton", s.skeleton);
    if (const json::Value* pl = v.get("plane"); pl && pl->isObject()) {
        const auto o = point3(pl->get("origin")), x = point3(pl->get("x")), y = point3(pl->get("y"));
        if (o && x && y) {
            ON_Plane p(*o, ON_3dVector(*x), ON_3dVector(*y));
            if (p.IsValid()) s.plane = p;
        }
    }
    if (const auto at = point3(v.get("at"))) s.plane.origin = *at, s.plane.UpdateEquation();
    if (!fieldFrom(v, s.field, why)) return std::nullopt;  // flat field keys
    if (const json::Value* f = v.get("field"); f && f->isObject())
        if (!fieldFrom(*f, s.field, why)) return std::nullopt;
    if (const json::Value* c = v.get("cut")) {
        if (c->isString()) {
            json::Value m = json::Value::object();
            m.set("mode", *c);
            if (!word(m, "mode", cutModeNames(), s.cut.mode, why)) return std::nullopt;
        } else if (c->isObject()) {
            if (!word(*c, "mode", cutModeNames(), s.cut.mode, why)) return std::nullopt;
            if (const json::Value* b = c->get("boundary"); b && b->isNumber()) s.boundary = ObjectId(b->n);
            number(*c, "frame", s.cut.frame);
            if (!word(*c, "fadeFrom", {"boundary", "point"}, s.cut.fadeFrom, why)) return std::nullopt;
            number(*c, "fadeDistance", s.cut.fadeDistance);
            number(*c, "fadeMin", s.cut.fadeMin);
            if (const auto p = point3(c->get("fadePoint"))) {
                // a point in the model: into the pattern's plane
                const ON_3dVector d = *p - s.plane.origin;
                s.cut.fadePoint = c->get("fadePoint")->items.size() > 2 ? Vec2{d * s.plane.xaxis, d * s.plane.yaxis} : Vec2{p->x, p->y};
                if (c->get("fadeFrom") == nullptr) s.cut.fadeFrom = "point";
            }
        }
    }
    if (const json::Value* m = v.get("map")) {
        if (m->isString()) {
            json::Value w = json::Value::object();
            w.set("mode", *m);
            if (!word(w, "mode", mapModeNames(), s.map, why)) return std::nullopt;
        } else if (m->isObject()) {
            if (!word(*m, "mode", mapModeNames(), s.map, why)) return std::nullopt;
            if (const json::Value* b = m->get("surface"); b && b->isNumber()) s.surface = ObjectId(b->n);
            integer(*m, "face", s.face);
            integer(*m, "periods", s.periods);
            flag(*m, "rims", s.rims);
            flag(*m, "swap", s.swap);
            flag(*m, "flip", s.flip);
        }
    }
    if (const auto problems = checkPattern(s); !problems.empty()) {
        if (why) *why = problems.front();
        return std::nullopt;
    }
    return s;
}

std::vector<std::string> checkPattern(const PatternSpec& s)
{
    std::vector<std::string> p;
    const FieldSpec& f = s.field;
    if (f.count < 1 || f.count > 96) p.push_back("count must be 1 to 96");
    if (f.rings < 0 || f.rings > 12) p.push_back("rings must be 0 to 12");
    if (f.nx < 1 || f.nx > 60 || f.ny < 1 || f.ny > 60) p.push_back("the lattice is 1 to 60 cells each way");
    if (f.spacing < 0 || f.dx < 0 || f.dy < 0 || f.inner < 0 || f.outer < 0) p.push_back("spacings and radii must not be below 0");
    if (s.bar < 0 || s.depth < 0 || s.layers < 0 || s.layers > 6) p.push_back("bar and depth must not be below 0, layers 0 to 6");
    if (s.periods < 0 || s.periods > 400) p.push_back("periods must be 0 to 400");
    if (s.cut.frame < 0 || s.cut.fadeDistance < 0 || s.cut.fadeMin < 0 || s.cut.fadeMin >= 1) p.push_back("frame and fade distance not below 0, fade min 0 to 1");
    if ((f.symmetry == "roll" || f.symmetry == "unroll") && s.cut.mode != "none")
        p.push_back("a rolled or unrolled field is cut by its own rims: give it no cut (Mode=None)");
    if ((f.symmetry == "roll" || f.symmetry == "unroll") && s.map != "none") p.push_back("a rolled or unrolled field is already mapped (log-polar)");
    if (s.map == "ring" && f.symmetry != "wallpaper") p.push_back("Ring needs a wallpaper field (copies side by side)");
    return p;
}

// ---------------------------------------------------------------- building

PatternResult buildPattern(const PatternSpec& s, const PatternInputs& in, double tol)
{
    PatternResult R;
    const double bar = s.bar > 0 ? s.bar : (in.cellBar > 0 ? in.cellBar : 6);
    const int layers = std::clamp(s.layers > 0 ? s.layers : std::max(1, in.cellLayers), 1, 6);
    R.bar = bar;
    R.layers = layers;
    if (in.cell.empty()) {
        R.why = "the cell has no centre lines";
        return R;
    }
    if (const auto problems = checkPattern(s); !problems.empty()) {
        R.why = problems.front();
        return R;
    }
    tol = std::max(tol, 1e-6);
    const FieldSpec& fs = s.field;
    const double fw = s.cut.frame > 0 ? s.cut.frame : bar;
    std::string why;
    auto exactSkeleton = [&](const std::vector<ProductCurve>& sk) {
        if (!s.skeleton) return;
        for (const ProductCurve& c : mergeCurves(sk)) R.skeleton.push_back(exactCurve(s.plane, c));
    };
    auto say = [&](const std::string& field, const std::string& cut) {
        R.summary = groupLabel(fs) + " of " + s.cell + ", " + std::to_string(R.copies) + " copies" + cut + "; " + std::to_string(R.pieces) +
                    (R.pieces == 1 ? " piece" : " pieces") + ", " + std::to_string(R.openings) + " openings, bars " + shortNum(bar) +
                    (s.depth > 0 ? ", " + shortNum(s.depth) + " deep" : std::string(", flat")) + field;
    };

    // ---- roll: a strip rolled into a ring by the log-polar map
    if (fs.symmetry == "roll") {
        const Field f = makeField(in.cell, fs);
        if (!f.ok()) { R.why = f.why; return R; }
        const int P = std::max(1, fs.count);
        const double L = P * f.dx;
        const Box2 fb = boxOf(f.curves);
        const double y0 = fb.y0, y1 = fb.y1;
        const Boundary rect = rectangleBoundary(-1.5 * f.dx, y0, L + 1.5 * f.dx, y1);
        CutSpec frame;
        frame.mode = "frame";
        frame.frame = fw;
        const CutResult cr = cutField(f, &rect, frame, bar, layers);
        if (!cr.ok()) { R.why = cr.why; return R; }
        const double inner = fs.inner > 0 ? fs.inner : L / kTau;
        const Morph m = rollMorph(L, inner, y0, s.plane);
        const double rOut = inner * std::exp(kTau * ((y1 - y0) + fw / 2) / L), rIn = inner * std::exp(-kTau * (fw / 2) / L);
        std::vector<std::unique_ptr<ON_Curve>> outer;
        outer.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(s.plane, rOut)));
        outer.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(s.plane, rIn)));
        std::vector<std::vector<std::unique_ptr<ON_Curve>>> openings(cr.regions.openings.size());
        std::vector<std::vector<const ON_Curve*>> openingRaw(cr.regions.openings.size());
        for (size_t k = 0; k < cr.regions.openings.size(); ++k)
            for (const BarLoop& l : cr.regions.openings[k]) {
                const Vec2 c = loopCentre(l);
                if (!(c.x >= -1e-7 * L && c.x < L * (1 - 1e-7))) continue;  // one of each repeat round
                if (auto lc = bentLoop(l, [&](const ProductCurve&) { return m; }, tol)) openings[k].push_back(std::move(lc));
            }
        for (size_t k = 0; k < openings.size(); ++k) openingRaw[k] = raw(openings[k]);
        R.bars = barsBrepFromCurves(s.plane, raw(outer), openingRaw, s.depth, tol, why);
        if (!R.bars) { R.why = why; return R; }
        if (s.skeleton) {
            const Boundary one = rectangleBoundary(0, y0 - 2 * fw - 1, L, y1 + 2 * fw + 1);
            for (const ProductCurve& c : clipCurves(cr.skeleton, one))
                if (auto rc = rollCurve(c, L, inner, y0, s.plane, tol, R.exact)) R.skeleton.push_back(std::move(rc));
        }
        R.exact = false;
        R.copies = P * std::max(1, fs.ny) * groupOrder(fs.group);
        R.openings = openings.empty() ? 0 : int(openings[0].size());
        R.pieces = 1;
        R.periods = P;
        say(" (log-polar: bent curves, fitted within the tolerance, not rule geometry)", "; rims " + shortNum(fw));
        return R;
    }

    // ---- unroll: the rings of a rotation field unrolled into a strip
    if (fs.symmetry == "unroll") {
        FieldSpec rs = fs;
        rs.symmetry = "rotation";
        const Field f = makeField(in.cell, rs);
        if (!f.ok()) { R.why = f.why; return R; }
        const Box2 fb = boxOf(f.curves);
        const double R1 = fs.outer > 0 ? fs.outer : std::min({std::fabs(fb.x0), std::fabs(fb.x1), std::fabs(fb.y0), std::fabs(fb.y1)});
        const double R0 = fs.inner > 0 ? fs.inner : R1 / 4;
        if (!(R0 > 0) || !(R1 > R0 + fw)) { R.why = "unroll needs an outer radius above the inner one"; return R; }
        const Boundary ann = annulusBoundary({0, 0}, R0, R1);
        CutSpec frame;
        frame.mode = "frame";
        frame.frame = fw;
        const CutResult cr = cutField(f, &ann, frame, bar, 1);
        if (!cr.ok()) { R.why = cr.why; return R; }
        const double L = kTau * R0;
        ProductCurve seam;
        seam.isArc = false;
        seam.p0 = {R0 - fw, 0};
        seam.p1 = {R1 + fw, 0};
        std::vector<BarLoop> solid = cr.regions.outer;
        for (const BarLoop& l : cr.regions.openings[0]) solid.push_back(l);
        const std::vector<RegionFace> faces = splitRegion(solid, {seam}, nullptr);
        auto morphOf = [&](const ProductCurve& e) {
            Vec2 mid = midOf(e);
            // one branch for every part: angles 0 to 2π, a part by the seam taking its own side of it (the face's side:
            // the loops run with the face on their left; a run along the seam itself is on the side its face is)
            Vec2 t;
            if (e.isArc) {
                const double a = e.a0 + e.sweep / 2, sg = e.sweep < 0 ? -1 : 1;
                t = {-std::sin(a) * sg, std::cos(a) * sg};
            } else {
                const double l = std::hypot(e.p1.x - e.p0.x, e.p1.y - e.p0.y);
                t = l > 0 ? Vec2{(e.p1.x - e.p0.x) / l, (e.p1.y - e.p0.y) / l} : Vec2{1, 0};
            }
            const double eps = 1e-6 * R1;
            mid = {mid.x - t.y * eps, mid.y + t.x * eps};
            double th = std::atan2(mid.y, mid.x);
            if (th < 0) th += kTau;
            return unrollMorph(L, R0, th < kPi ? -kPi / 2 : kPi / 2, s.plane);
        };
        auto split = [](const ProductCurve& e) { return partsByAngle(e, kPi / 4); };
        std::vector<std::unique_ptr<ON_Curve>> outer, holes;
        for (const RegionFace& fc : faces) {
            if (auto c = bentLoop(fc.outer, morphOf, tol, split)) outer.push_back(std::move(c));
            for (const BarLoop& h : fc.holes)
                if (auto c = bentLoop(h, morphOf, tol, split)) holes.push_back(std::move(c));
        }
        R.bars = barsBrepFromCurves(s.plane, raw(outer), {raw(holes)}, s.depth, tol, why);
        if (!R.bars) { R.why = why; return R; }
        if (s.skeleton) {
            std::vector<ProductCurve> sk = cr.skeleton;
            const size_t n = sk.size();
            sk.push_back(seam);
            for (const auto& [pc, src] : splitCurves(sk)) {
                if (src < 0 || size_t(src) >= n) continue;
                for (const ProductCurve& part : partsByAngle(pc, kPi / 4))
                    if (auto c = bent(part, morphOf(part), tol)) R.skeleton.push_back(std::move(c));
            }
        }
        R.exact = false;
        R.copies = int(f.copies.size());
        R.openings = int(holes.size());
        R.pieces = int(faces.size());
        say(" (log-polar: bent curves, fitted within the tolerance, not rule geometry)", "; annulus " + shortNum(R0) + " to " + shortNum(R1));
        return R;
    }

    // ---- ring: a band of whole copies round a closed surface, the seam closing
    if (s.map == "ring") {
        if (!in.surface) { R.why = "Ring needs a surface"; return R; }
        const ON_Surface& srf = *in.surface;
        const int cd = srf.IsClosed(0) ? 0 : srf.IsClosed(1) ? 1 : -1;
        if (cd < 0) { R.why = "the surface is not closed round (a cylinder, a ring, a surface of revolution is)"; return R; }
        const int od = 1 - cd;
        const ON_Interval Uc = srf.Domain(cd), Vo = srf.Domain(od);
        const double vmid = Vo.Mid();
        std::unique_ptr<ON_Curve> iso(srf.IsoCurve(cd, vmid));
        double C = 0;
        if (!iso || !((C = geval::curveLength(*iso)) > 0)) { R.why = "the surface's round has no length"; return R; }
        FieldSpec probeSpec = fs;
        probeSpec.nx = 1;
        const Field probe = makeField(in.cell, probeSpec);
        if (!probe.ok()) { R.why = probe.why; return R; }
        const double dx = probe.dx;
        const int P = s.periods > 0 ? s.periods : std::max(1, int(std::lround(C / dx)));
        const double L = P * dx;
        const Field f = makeField(in.cell, fs, Vec2{-2 * dx, L + 2 * dx});
        if (!f.ok()) { R.why = f.why; return R; }
        const Box2 fb = boxOf(f.curves);
        const double y0 = fb.y0, y1 = fb.y1;
        CutResult cr;
        if (s.rims) {
            const Boundary rect = rectangleBoundary(-1.5 * dx, y0, L + 1.5 * dx, y1);
            CutSpec frame;
            frame.mode = "frame";
            frame.frame = fw;
            cr = cutField(f, &rect, frame, bar, 1);
        } else
            cr = cutField(f, nullptr, CutSpec{}, bar, 1);
        if (!cr.ok()) { R.why = cr.why; return R; }
        const double big = (y1 - y0) + 10 * fw + 1;
        std::vector<ProductCurve> seams(2);
        for (int k = 0; k < 2; ++k) {
            seams[size_t(k)].isArc = false;
            seams[size_t(k)].p0 = {k * L, y0 - big};
            seams[size_t(k)].p1 = {k * L, y1 + big};
        }
        std::vector<BarLoop> solid = cr.regions.outer;
        for (const BarLoop& l : cr.regions.openings[0]) solid.push_back(l);
        const std::vector<RegionFace> faces = splitRegion(solid, seams, [&](Vec2 p) { return p.x > 0 && p.x < L; });
        if (faces.empty()) { R.why = "nothing of the band is left"; return R; }
        R.bars = facesBrep(s.plane, faces, s.depth, tol, why);
        if (!R.bars) { R.why = why; return R; }
        const Boundary one = rectangleBoundary(0, y0 - big, L, y1 + big);
        const std::vector<ProductCurve> sk = clipCurves(cr.skeleton, one);
        exactSkeleton(sk);
        // the map: x round the closed direction (L to the whole round), y along the other keeping the cells' shape
        ON_3dPoint p0;
        ON_3dVector d0, d1;
        srf.Ev1Der(cd == 0 ? Uc.Mid() : vmid, cd == 0 ? vmid : Uc.Mid(), p0, d0, d1);
        const double speed = std::max(1e-12, (od == 0 ? d0 : d1).Length());
        const double k = C / L, ymid = (y0 + y1) / 2;
        SurfaceMap sm;
        sm.s = in.surface;
        const bool flip = s.flip;
        sm.param = [=](double x, double y, double& u, double& v) {
            double t = x / L;
            if (flip) t = 1 - t;
            const double pc = Uc.ParameterAt(t), po = vmid + (y - ymid) * k / speed;
            if (cd == 0) u = pc, v = po;
            else u = po, v = pc;
        };
        const Morph m = sm.morph();
        std::string w2;
        // on the surface a period at a time (a face going all the way round does not bend well in one), joined after
        std::vector<ProductCurve> cuts;
        for (int k = 0; k <= P; ++k) {
            ProductCurve c;
            c.isArc = false;
            c.p0 = {k * dx, y0 - big};
            c.p1 = {k * dx, y1 + big};
            cuts.push_back(c);
        }
        const std::vector<RegionFace> periods = splitRegion(solid, cuts, [&](Vec2 p) { return p.x > 0 && p.x < L; });
        auto flat = facesBrep(ON_xy_plane, periods, 0, tol, w2);
        if (flat) {
            Deformed d = deform(*flat, m, tol);
            if (auto* b = ON_Brep::Cast(d.geometry.get())) {
                d.geometry.release();
                R.mappedBars = joined(std::unique_ptr<ON_Brep>(b), tol * 10);
            }
            else w2 = d.why;
        }
        // the seam: the mapped ends of the centre lines meeting x = 0 and x = L
        std::vector<std::pair<double, ON_3dPoint>> at0, atL;
        for (const ProductCurve& c : sk) {
            auto mc = bent(c, m, tol);
            if (!mc) continue;
            const Vec2 a = c.isArc ? polar2(c.c, c.r, c.a0) : c.p0, b = c.isArc ? polar2(c.c, c.r, c.a0 + c.sweep) : c.p1;
            for (const auto& [q, P3] : {std::pair{a, mc->PointAtStart()}, std::pair{b, mc->PointAtEnd()}}) {
                if (std::fabs(q.x) < 1e-7 * L) at0.push_back({q.y, P3});
                if (std::fabs(q.x - L) < 1e-7 * L) atL.push_back({q.y, P3});
            }
            if (s.skeleton) R.mappedSkeleton.push_back(std::move(mc));
        }
        R.seamGap = 0;
        for (const auto& [y, p] : at0) {
            double best = 1e300, gap = 0;
            for (const auto& [y2, p2] : atL)
                if (std::fabs(y2 - y) < best) best = std::fabs(y2 - y), gap = p.DistanceTo(p2);
            if (best < 1e-6 * L) R.seamGap = std::max(R.seamGap, gap);
        }
        R.copies = P * std::max(1, fs.ny) * groupOrder(fs.group);
        R.periods = P;
        R.solidSkeleton = cr.skeleton;
        R.solidHalfWidths = cr.halfWidths;
        R.solidMorph = m;
        for (int i = 0; i <= P; ++i) R.solidCuts.push_back(i * dx);
        R.solidScale = k;
        R.pieces = int(faces.size());
        int holes = 0;
        for (const RegionFace& fc : faces) holes += int(fc.holes.size());
        R.openings = holes;
        say("; round the surface: " + std::to_string(P) + " copies, seam gap " + shortNum(R.seamGap) + " (mapped: bent within the tolerance)",
            s.rims ? "; rims " + shortNum(fw) : std::string());
        if (!R.mappedBars) R.summary += ". The bars could not be put on the surface: " + w2;
        return R;
    }

    // ---- rotation or wallpaper in the plane, cut, maybe fitted onto a surface
    const Field f = makeField(in.cell, fs);
    if (!f.ok()) { R.why = f.why; return R; }
    const Boundary* b = in.boundary ? &*in.boundary : nullptr;
    const CutResult cr = cutField(f, b, s.cut, bar, layers);
    if (!cr.ok()) { R.why = cr.why; return R; }
    if (cr.flush) R.bars = facesBrep(s.plane, cr.faces, s.depth, tol, why);
    else R.bars = barsBrep(planeGraph(s.plane), cr.regions, s.depth, tol, why);
    if (!R.bars) { R.why = why; return R; }
    exactSkeleton(cr.skeleton);
    R.solidSkeleton = cr.skeleton;
    R.solidHalfWidths = cr.halfWidths;
    R.solidFlush = cr.flush;
    if (cr.flush) R.solidFaces = cr.faces;
    R.copies = int(f.copies.size());
    R.units = f.units;
    R.keptUnits = cr.keptUnits;
    R.dropped = cr.dropped;
    R.pieces = cr.pieces();
    const auto ol = cr.openingLoops();
    R.openings = ol.empty() ? 0 : int(ol[0].size());
    std::string cutSaid;
    if (s.cut.mode != "none") {
        cutSaid = "; cut " + s.cut.mode;
        if (s.cut.mode == "whole") cutSaid += " (" + std::to_string(cr.keptUnits) + " of " + std::to_string(f.units) + " cells kept)";
        if (s.cut.mode == "fade")
            cutSaid += " (over " + shortNum(cr.fadeDistance) + ", " + std::to_string(cr.dropped) + " pieces faded out" +
                       (cr.scraps ? ", " + std::to_string(cr.scraps) + " scraps left loose dropped" : std::string()) + ")";
        if (s.cut.mode == "frame") cutSaid += " (frame " + shortNum(fw) + ")";
        if (in.boundary && in.boundary->approximated) cutSaid += "; the boundary's free parts followed by short lines";
    }
    std::string mapSaid;
    if (s.map == "fit") {
        if (!in.surface) { R.why = "Fit needs a surface"; return R; }
        Box2 bb;
        for (const BarLoop& l : cr.outerLoops())
            for (const Vec2& p : loopPoints(l, 3)) bb.grow(p);
        if (!bb.valid() || !(bb.width() > 0) || !(bb.height() > 0)) { R.why = "the pattern has no extent to fit"; return R; }
        SurfaceMap sm;
        sm.s = in.surface;
        const ON_Interval U = in.surface->Domain(0), V = in.surface->Domain(1);
        const bool swap = s.swap, flip = s.flip;
        sm.param = [=](double x, double y, double& u, double& v) {
            double fu = (x - bb.x0) / bb.width(), fv = (y - bb.y0) / bb.height();
            if (swap) std::swap(fu, fv);
            if (flip) fu = 1 - fu;
            u = U.ParameterAt(fu), v = V.ParameterAt(fv);
        };
        const Morph m = sm.morph();
        R.solidMorph = m;
        std::string w2;
        std::unique_ptr<ON_Brep> flat;
        if (cr.flush) flat = facesBrep(ON_xy_plane, cr.faces, 0, tol, w2);
        else flat = barsBrep(planeGraph(ON_xy_plane), cr.regions, 0, tol, w2);
        if (flat) {
            Deformed d = deform(*flat, m, tol);
            if (auto* bb2 = ON_Brep::Cast(d.geometry.get())) {
                d.geometry.release();
                R.mappedBars.reset(bb2);
            }
        }
        if (s.skeleton)
            for (const ProductCurve& c : mergeCurves(cr.skeleton))
                if (auto mc = bent(c, m, tol)) R.mappedSkeleton.push_back(std::move(mc));
        mapSaid = "; fitted onto the surface (mapped: bent within the tolerance)";
        if (!R.mappedBars) mapSaid += ", but the bars could not be put on it";
    }
    say(mapSaid, cutSaid);
    return R;
}

// ---------------------------------------------------------------- in a document

std::vector<std::string> patternNames(const Document& doc)
{
    std::vector<std::string> out;
    for (const Object& o : doc.objects()) {
        const std::string v = userString(o, kPatternKey);
        const size_t bar = v.rfind('|');
        if (bar != std::string::npos && v.substr(bar + 1) == "bars") out.push_back(v.substr(0, bar));
    }
    return out;
}

std::string nextPatternName(const Document& doc)
{
    const auto names = patternNames(doc);
    for (int i = 1;; ++i) {
        const std::string n = "Field" + std::to_string(i);
        if (std::find(names.begin(), names.end(), n) == names.end()) return n;
    }
}

ObjectId patternBars(const Document& doc, const std::string& name)
{
    const std::string want = name + "|bars";
    for (const Object& o : doc.objects())
        if (userString(o, kPatternKey) == want) return o.id;
    return 0;
}

std::vector<std::pair<ObjectId, std::string>> patternObjects(const Document& doc, const std::string& name)
{
    std::vector<std::pair<ObjectId, std::string>> out;
    const std::string prefix = name + "|";
    for (const Object& o : doc.objects()) {
        const std::string v = userString(o, kPatternKey);
        if (v.rfind(prefix, 0) == 0) out.emplace_back(o.id, v.substr(prefix.size()));
    }
    return out;
}

std::optional<PatternSpec> loadPattern(const Document& doc, const std::string& name)
{
    const Object* o = doc.find(patternBars(doc, name));
    if (!o) return std::nullopt;
    auto v = json::parse(userString(*o, kPatternSpecKey));
    if (!v) return std::nullopt;
    return patternFromJson(*v, PatternSpec{}, nullptr);
}

namespace {

std::shared_ptr<const ON_Surface> surfaceOf(const Object& o, int face)
{
    if (const auto* b = ON_Brep::Cast(o.geometry.get())) {
        if (face < 0 || face >= b->m_F.Count()) return nullptr;
        const ON_Surface* s = b->m_F[face].SurfaceOf();
        return s ? std::shared_ptr<const ON_Surface>(s->DuplicateSurface()) : nullptr;
    }
    if (const auto* e = ON_Extrusion::Cast(o.geometry.get())) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        if (!b || face < 0 || face >= b->m_F.Count()) return nullptr;
        const ON_Surface* s = b->m_F[face].SurfaceOf();
        return s ? std::shared_ptr<const ON_Surface>(s->DuplicateSurface()) : nullptr;
    }
    if (const auto* s = ON_Surface::Cast(o.geometry.get())) return std::shared_ptr<const ON_Surface>(s->DuplicateSurface());
    return nullptr;
}

std::string crcOf(const Document& doc, ObjectId id)
{
    const Object* o = id ? doc.find(id) : nullptr;
    if (!o || !o->geometry) return "-";
    return std::to_string(o->geometry->DataCRC(0));
}

int childLayer(Document& doc, const std::string& name, ON_Color color)
{
    int top = -1;
    const auto& L = doc.layers();
    for (size_t i = 0; i < L.size(); ++i)
        if (L[i].parent == -1 && L[i].name == "Tracery") top = int(i);
    if (top < 0) {
        designLayers(doc);
        for (size_t i = 0; i < doc.layers().size(); ++i)
            if (doc.layers()[i].parent == -1 && doc.layers()[i].name == "Tracery") top = int(i);
    }
    if (top < 0) return -1;
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].parent == top && doc.layers()[i].name == name) return int(i);
    Layer l;
    l.name = name;
    l.color = color;
    l.parent = top;
    return doc.addLayer(l);
}

std::map<std::string, std::string>& failedSigs()
{
    static std::map<std::string, std::string> m;
    return m;
}

[[maybe_unused]] const bool kHooked = [] {
    addStepEndHook([](Document& doc) {
        if (patternNames(doc).empty()) return;
        followDesigns(doc);  // a cell that is a design takes its history values first (idempotent)
        for (const std::string& line : followPatterns(doc)) stepMessage(line);
    }, StepPass::TraceryPattern);
    return true;
}();

}  // namespace

std::optional<PatternInputs> patternInputs(const Document& doc, const PatternSpec& s, std::string& why)
{
    PatternInputs in;
    auto g = loadGraph(doc, s.cell, &why);
    if (!g) {
        why = "no tracery graph " + s.cell + " for the cell";
        return std::nullopt;
    }
    const Evaluation e = evaluate(*g);
    in.cell = skeletonOf(e);
    in.cellBar = rootValue(*g, "w", 6);
    in.cellLayers = int(std::lround(rootValue(*g, "layers", 1)));
    const bool needsBoundary = s.cut.mode == "cut" || s.cut.mode == "frame" || s.cut.mode == "whole" || (s.cut.mode == "fade" && s.cut.fadeFrom != "point");
    if (s.boundary) {
        const Object* o = doc.find(s.boundary);
        const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) {
            if (needsBoundary) {
                why = "the boundary curve (object " + std::to_string(s.boundary) + ") is not there";
                return std::nullopt;
            }
        } else {
            std::string w;
            in.boundary = boundaryFromCurve(*c, s.plane, doc.absoluteTolerance(), w);
            if (!in.boundary && needsBoundary) {
                why = w;
                return std::nullopt;
            }
        }
    } else if (needsBoundary) {
        why = "the cut needs a boundary curve";
        return std::nullopt;
    }
    if (s.map != "none") {
        const Object* o = doc.find(s.surface);
        if (o) in.surface = surfaceOf(*o, s.face);
        if (!in.surface) {
            why = "the surface (object " + std::to_string(s.surface) + ", face " + std::to_string(s.face) + ") is not there";
            return std::nullopt;
        }
    }
    return in;
}

std::string patternSignature(const Document& doc, const PatternSpec& s)
{
    std::string sig;
    if (auto g = loadGraph(doc, s.cell)) {
        sig = toText(*g);
        for (const ON_3dVector& v : {ON_3dVector(g->plane.origin), g->plane.xaxis, g->plane.yaxis}) sig += "|" + num(v.x) + "," + num(v.y) + "," + num(v.z);
    }
    sig += "#" + crcOf(doc, s.boundary) + "#" + (s.map != "none" ? crcOf(doc, s.surface) : std::string("-")) + "#" + json::write(patternJson(s));
    return sig;
}

PatternApplied applyPattern(Document& doc, const std::string& name, const PatternSpec& s, const std::string& step)
{
    PatternApplied out;
    std::string why;
    auto in = patternInputs(doc, s, why);
    if (!in) {
        out.summary = name + ": " + why + ".";
        return out;
    }
    out.result = buildPattern(s, *in, doc.absoluteTolerance());
    PatternResult& R = out.result;
    if (!R.ok()) {
        out.summary = name + ": " + (R.why.empty() ? std::string("no bars") : R.why) + ".";
        return out;
    }
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    const DesignLayers L = designLayers(doc);
    const int mappedLayer = (R.mappedBars || !R.mappedSkeleton.empty()) ? childLayer(doc, "Mapped", ON_Color(46, 92, 140)) : -1;
    std::map<std::string, ObjectId> existing;
    for (const auto& [id, key] : patternObjects(doc, name)) existing.emplace(key, id);
    std::set<std::string> made;
    auto put = [&](const std::string& key, const ON_Geometry& g, int layer) -> ObjectId {
        made.insert(key);
        auto it = existing.find(key);
        if (it != existing.end()) {
            doc.replace(it->second, g);
            return it->second;
        }
        const ObjectId id = doc.add(g, layer);
        if (id) setStrings(doc, id, {{kPatternKey, name + "|" + key}});
        return id;
    };
    out.bars = put("bars", *R.bars, L.bars);
    if (out.bars) {
        doc.setObjectName(out.bars, name + " bars");
        setStrings(doc, out.bars, {{kPatternSpecKey, json::write(patternJson(s))}, {kPatternSigKey, patternSignature(doc, s)}});
        out.objects.push_back(out.bars);
    }
    for (size_t i = 0; i < R.skeleton.size(); ++i)
        if (R.skeleton[i])
            if (ObjectId id = put("s#" + std::to_string(i), *R.skeleton[i], L.skeleton)) out.objects.push_back(id);
    if (R.mappedBars) {
        out.mappedBars = put("mbars", *R.mappedBars, mappedLayer);
        if (out.mappedBars) {
            doc.setObjectName(out.mappedBars, name + " on the surface");
            out.objects.push_back(out.mappedBars);
        }
    }
    for (size_t i = 0; i < R.mappedSkeleton.size(); ++i)
        if (R.mappedSkeleton[i])
            if (ObjectId id = put("ms#" + std::to_string(i), *R.mappedSkeleton[i], mappedLayer)) out.objects.push_back(id);
    for (const auto& [key, id] : existing)
        if (!made.count(key)) doc.remove(id);
    if (own) doc.endUndo();
    failedSigs().erase(name);
    out.ok = out.bars != 0;
    out.summary = name + ": " + R.summary + ".";
    return out;
}

bool deletePattern(Document& doc, const std::string& name, const std::string& step)
{
    const auto objs = patternObjects(doc, name);
    if (objs.empty()) return false;
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    for (const auto& [id, key] : objs) doc.remove(id);
    if (own) doc.endUndo();
    return true;
}

std::vector<std::string> followPatterns(Document& doc)
{
    std::vector<std::string> said;
    for (const std::string& name : patternNames(doc)) {
        const ObjectId bars = patternBars(doc, name);
        const Object* o = doc.find(bars);
        if (!o) continue;
        auto s = loadPattern(doc, name);
        if (!s) continue;
        const std::string sig = patternSignature(doc, *s);
        if (userString(*o, kPatternSigKey) == sig) continue;
        auto fs = failedSigs().find(name);
        if (fs != failedSigs().end() && fs->second == sig) continue;
        const PatternApplied a = applyPattern(doc, name, *s, "Tracery pattern");
        if (!a.ok) {
            failedSigs()[name] = sig;
            said.push_back(a.summary + " It keeps its last shape.");
        } else
            said.push_back(name + " made again from its cell (" + std::to_string(a.result.openings) + " openings).");
    }
    return said;
}

json::Value patternCall(Document& doc, const std::string& op, const std::string& name0, const json::Value& data, std::string& why)
{
    using json::Value;
    auto answer = [&](const std::string& name, const PatternApplied* a) {
        Value o = Value::object();
        o.set("name", Value::string(name));
        if (auto s = loadPattern(doc, name)) o.set("spec", patternJson(*s));
        o.set("bars", Value::number(double(patternBars(doc, name))));
        Value ids = Value::array();
        for (const auto& [id, key] : patternObjects(doc, name)) {
            if (key == "mbars") o.set("mappedBars", Value::number(double(id)));
            ids.push(Value::number(double(id)));
        }
        o.set("objects", ids);
        if (a) {
            const PatternResult& R = a->result;
            o.set("summary", Value::string(a->summary));
            o.set("copies", Value::number(R.copies));
            o.set("openings", Value::number(R.openings));
            o.set("pieces", Value::number(R.pieces));
            o.set("centreLines", Value::number(double(R.skeleton.size())));
            if (R.keptUnits >= 0) o.set("keptCells", Value::number(R.keptUnits));
            if (R.periods) o.set("periods", Value::number(R.periods));
            if (R.seamGap >= 0) o.set("seamGap", Value::number(R.seamGap));
            o.set("exact", Value::boolean(R.exact));
        }
        return o;
    };
    if (op == "patterns") {
        Value a = Value::array();
        for (const std::string& n : patternNames(doc)) a.push(Value::string(n));
        return a;
    }
    std::string name = name0;
    if (op == "pattern") {
        if (!patternBars(doc, name)) return why = "no tracery pattern " + name, Value();
        return answer(name, nullptr);
    }
    if (op == "delete") {
        if (!deletePattern(doc, name, "code: tracery pattern")) return why = "no tracery pattern " + name, Value();
        return Value::boolean(true);
    }
    PatternSpec base;
    if (op == "field") {
        if (const std::string ex = data.str("example"); !ex.empty()) {
            ON_3dPoint at = ON_3dPoint::Origin;
            if (const json::Value* p = data.get("at"); p && p->isArray() && p->items.size() >= 2)
                at = ON_3dPoint(p->items[0].n, p->items[1].n, p->items.size() > 2 ? p->items[2].n : 0);
            PatternApplied a;
            const std::string made = makePatternExample(doc, ex, at, "code: tracery field", why, &a);
            if (made.empty()) return Value();
            return answer(made, &a);
        }
        if (name.empty()) name = data.str("name");
        if (name.empty()) name = nextPatternName(doc);
        if (patternBars(doc, name)) return why = "there is a tracery pattern " + name + " already", Value();
        // the cell: given, else the last design
        const auto designs = designNames(doc);
        if (!designs.empty()) base.cell = designs.back();
        if (!data.get("cell") && designs.empty()) {
            const auto graphs = graphNames(doc);
            if (!graphs.empty()) base.cell = graphs.back();
        }
        if (auto g = loadGraph(doc, data.str("cell", base.cell))) base.plane = g->plane;
        auto s = patternFromJson(data, base, &why);
        if (!s) return Value();
        if (!loadGraph(doc, s->cell)) return why = "no tracery graph " + s->cell + " for the cell", Value();
        const PatternApplied a = applyPattern(doc, name, *s, "code: tracery field");
        if (!a.ok) return why = a.summary, Value();
        return answer(name, &a);
    }
    if (op == "cut" || op == "map" || op == "set") {
        if (name.empty()) {
            const auto names = patternNames(doc);
            if (names.empty()) return why = "no tracery pattern", Value();
            name = names.back();
        }
        auto cur = loadPattern(doc, name);
        if (!cur) return why = "no tracery pattern " + name, Value();
        Value wrapped = Value::object();
        if (op == "set") wrapped = data;
        else wrapped.set(op, data);
        if (op == "map" && !data.get("face") && data.str("mode") == "ring")
            if (const json::Value* sv = data.get("surface"); sv && sv->isNumber())
                if (const int f = roundFace(doc, ObjectId(sv->n)); f >= 0) {
                    json::Value m = data;
                    m.set("face", Value::number(f));
                    wrapped.set("map", m);
                }
        auto s = patternFromJson(wrapped, *cur, &why);
        if (!s) return Value();
        const PatternApplied a = applyPattern(doc, name, *s, "code: tracery " + op);
        if (!a.ok) return why = a.summary, Value();
        return answer(name, &a);
    }
    why = "dn.tracery: no pattern operation " + op;
    return Value();
}

}  // namespace dn::tracery

// ---------------------------------------------------------------- examples

namespace dn::tracery {

std::vector<std::string> patternExampleNames() { return {"carlisle", "rosefade", "rolled", "ringband"}; }

std::string patternExampleNote(const std::string& n)
{
    if (n == "carlisle") return "a panel of cusped quatrefoils in squares, cut by a rectangle through the outer cells and framed";
    if (n == "rosefade") return "rotating-petal roses in two rings round a centre, cut by a circle, the bars fading towards it";
    if (n == "rolled") return "a strip of quatrefoil squares rolled into a ring by the log-polar map, two rows growing outwards";
    if (n == "ringband") return "a band of quatrefoil squares round a cylinder, whole copies round, the seam closing";
    return {};
}

std::string makePatternExample(Document& doc, const std::string& raw, const ON_3dPoint& at, const std::string& step, std::string& why,
                               PatternApplied* applied)
{
    std::string name;
    for (char c : raw) name += char(std::tolower(static_cast<unsigned char>(c)));
    const auto names = patternExampleNames();
    if (std::find(names.begin(), names.end(), name) == names.end()) {
        why = "no pattern example " + raw + " (carlisle, rosefade, rolled, ringband)";
        return {};
    }
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    auto done = [&](const std::string& result) {
        if (own) doc.endUndo();
        return result;
    };
    auto cellAt = [&](const std::string& example, const ON_3dVector& off, MotifSpec* specOut) -> std::string {
        auto ms = motifExample(example);
        if (!ms) return {};
        if (specOut) *specOut = *ms;
        const std::string gname = nextDesignName(doc);
        auto g = motifGraph(*ms, gname, &why);
        if (!g) return {};
        g->plane = ON_Plane(at + off, ON_3dVector::XAxis, ON_3dVector::YAxis);
        const DesignResult r = addDesign(doc, *g, step, false);
        return r.ok ? gname : std::string();
    };
    PatternSpec s;
    s.plane = ON_Plane(at, ON_3dVector::XAxis, ON_3dVector::YAxis);
    MotifSpec ms;
    if (name == "carlisle") {
        // 6 x 4 squares of 100; the rectangle runs through the middle of the outer ones
        s.cell = cellAt("panel", ON_3dVector(-260, 150, 0), &ms);
        s.field.symmetry = "wallpaper";
        s.field.group = "p1";
        s.field.nx = 6, s.field.ny = 4;
        ON_Polyline pl;
        for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(500, 0, 0), ON_3dPoint(500, 300, 0), ON_3dPoint(0, 300, 0), ON_3dPoint(0, 0, 0)})
            pl.Append(at + ON_3dVector(p));
        s.boundary = doc.add(ON_PolylineCurve(pl));
        s.cut.mode = "frame";
        s.cut.frame = 2 * ms.bar;
    } else if (name == "rosefade") {
        s.cell = cellAt("rosette", ON_3dVector(-760, 0, 0), &ms);
        s.field.symmetry = "rotation";
        s.field.count = 6;
        s.field.rings = 1;
        s.field.spacing = 200;
        s.bar = 6;
        s.boundary = doc.add(ON_ArcCurve(ON_Circle(s.plane, 340)));
        s.cut.mode = "fade";
        s.cut.fadeDistance = 200;
        s.cut.fadeMin = 0.25;
    } else if (name == "rolled") {
        s.cell = cellAt("panel", ON_3dVector(-760, 0, 0), &ms);
        s.field.symmetry = "roll";
        s.field.group = "p1";
        s.field.count = 16;
        s.field.ny = 2;
    } else {  // ringband: 12 squares of 100 round, a cylinder of round 1200
        s.cell = cellAt("panel", ON_3dVector(-420, 0, 50), &ms);
        s.field.symmetry = "wallpaper";
        s.field.group = "p1";
        s.field.ny = 1;
        s.plane = ON_Plane(at + ON_3dVector(-120, -420, 0), ON_3dVector::XAxis, ON_3dVector::YAxis);
        const double r = 1200 / (2 * kPi);
        ON_Cylinder cyl(ON_Circle(ON_Plane(at, ON_3dVector::ZAxis), r), 180);
        std::unique_ptr<ON_Brep> cb(ON_BrepCylinder(cyl, false, false));
        s.surface = cb ? doc.add(*cb) : 0;
        s.map = "ring";
    }
    if (s.cell.empty()) {
        if (why.empty()) why = "the cell could not be made";
        return done({});
    }
    const std::string pname = nextPatternName(doc);
    PatternApplied a = applyPattern(doc, pname, s, step);
    if (!a.ok) {
        why = a.summary;
        return done({});
    }
    if (applied) *applied = std::move(a);
    return done(pname);
}

}  // namespace dn::tracery

namespace dn::tracery {

int roundFace(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return -1;
    for (int f = 0; f < 64; ++f) {
        auto s = surfaceOf(*o, f);
        if (!s) return -1;
        if (s->IsClosed(0) || s->IsClosed(1)) return f;
    }
    return -1;
}

}  // namespace dn::tracery
